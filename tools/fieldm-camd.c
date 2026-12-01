#define _FILE_OFFSET_BITS 32
#define _TIME_BITS 32
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define V4L2_CID_CAPTURE 0x009a092e
#define V4L2_CID_IS_STREAM 0x009a100e
#define FIMC_INPUT_BASE 0x20000000
#define BUFFER_COUNT 4
#define LOCK_PATH "/run/fieldm-camd.lock"
#define DEFAULT_IDLE_SECONDS 60

static volatile sig_atomic_t stop_requested;

struct mapped_buffer {
    void *planes[VIDEO_MAX_PLANES];
    size_t lengths[VIDEO_MAX_PLANES];
    unsigned int plane_count;
};

static void handle_signal(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

static int ioctl_retry(int fd, unsigned long request, void *argument)
{
    int result;
    do {
        result = ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}

static int set_control(int fd, unsigned int id, int value)
{
    struct v4l2_control control;
    memset(&control, 0, sizeof(control));
    control.id = id;
    control.value = value;
    return ioctl_retry(fd, VIDIOC_S_CTRL, &control);
}

static void yuyv_to_rgb24(const unsigned char *yuyv,
                          unsigned char *rgb,
                          unsigned int width,
                          unsigned int height)
{
    for (unsigned int y = 0; y < height; ++y) {
        for (unsigned int x = 0; x < width; ++x) {
            unsigned int pixel = y * width + x;
            unsigned int offset = (pixel / 2) * 4;
            int Y = yuyv[offset + ((pixel & 1) ? 2 : 0)];
            int U = yuyv[offset + 1];
            int V = yuyv[offset + 3];
            int r = (298 * (Y - 16) + 409 * (V - 128) + 128) >> 8;
            int g = (298 * (Y - 16) - 100 * (U - 128)
                     - 208 * (V - 128) + 128) >> 8;
            int b = (298 * (Y - 16) + 516 * (U - 128) + 128) >> 8;
            r = r < 0 ? 0 : (r > 255 ? 255 : r);
            g = g < 0 ? 0 : (g > 255 ? 255 : g);
            b = b < 0 ? 0 : (b > 255 ? 255 : b);
            unsigned int rgb_offset = pixel * 3;
            rgb[rgb_offset] = (unsigned char)r;
            rgb[rgb_offset + 1] = (unsigned char)g;
            rgb[rgb_offset + 2] = (unsigned char)b;
        }
    }
}

static void write_all(int fd, const void *data, size_t length)
{
    const unsigned char *bytes = data;
    while (length > 0) {
        ssize_t written = write(fd, bytes, length);
        if (written < 0) {
            if (errno == EINTR) continue;
            stop_requested = 1;
            return;
        }
        if (written == 0) {
            stop_requested = 1;
            return;
        }
        bytes += written;
        length -= (size_t)written;
    }
}

int main(int argc, char **argv)
{
    const char *camera = "front";
    unsigned int width = 640;
    unsigned int height = 480;
    unsigned int skip = 2;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--cam") && i + 1 < argc)
            camera = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%ux%u", &width, &height) != 2)
                return 2;
        } else if (!strcmp(argv[i], "--skip") && i + 1 < argc)
            skip = (unsigned int)strtoul(argv[++i], NULL, 0);
        else
            return 2;
    }
    if (strcmp(camera, "front") && strcmp(camera, "rear"))
        return 2;

    signal(SIGTERM, handle_signal);
    signal(SIGINT, handle_signal);
    signal(SIGPIPE, handle_signal);

    int lock_fd = open(LOCK_PATH, O_CREAT | O_RDWR, 0600);
    if (lock_fd < 0)
        return 1;
    if (flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
        close(lock_fd);
        return 3;
    }

    const char *device = !strcmp(camera, "rear")
        ? "/dev/video101" : "/dev/video102";
    unsigned int sensor = !strcmp(camera, "rear") ? 57 : 302;
    int input = (int)(FIMC_INPUT_BASE | sensor);
    int fd = -1;
    int stream_started = 0;
    struct mapped_buffer buffers[BUFFER_COUNT];
    memset(buffers, 0, sizeof(buffers));
    unsigned char *rgb = NULL;
    time_t idle_deadline = time(NULL) + DEFAULT_IDLE_SECONDS;

    fd = open(device, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        goto cleanup;
    if (ioctl_retry(fd, VIDIOC_S_INPUT, &input) < 0)
        goto cleanup;

    if (set_control(fd, V4L2_CID_CAPTURE, 1) < 0)
        goto cleanup;

    struct v4l2_format format;
    memset(&format, 0, sizeof(format));
    format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    format.fmt.pix_mp.width = width;
    format.fmt.pix_mp.height = height;
    format.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_YUYV;
    format.fmt.pix_mp.field = V4L2_FIELD_NONE;
    format.fmt.pix_mp.num_planes = 3;
    for (unsigned int plane = 0; plane < 3; ++plane) {
        format.fmt.pix_mp.plane_fmt[plane].bytesperline =
            plane == 0 ? width : 0;
        format.fmt.pix_mp.plane_fmt[plane].sizeimage =
            plane == 0 ? width * height * 2 : 0;
    }
    if (ioctl_retry(fd, VIDIOC_S_FMT, &format) < 0)
        goto cleanup;

    struct v4l2_streamparm streamparm;
    memset(&streamparm, 0, sizeof(streamparm));
    streamparm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    streamparm.parm.capture.timeperframe.numerator = 1;
    streamparm.parm.capture.timeperframe.denominator = 30;
    if (ioctl_retry(fd, VIDIOC_S_PARM, &streamparm) < 0)
        goto cleanup;

    struct v4l2_requestbuffers request;
    memset(&request, 0, sizeof(request));
    request.count = BUFFER_COUNT;
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    request.memory = V4L2_MEMORY_MMAP;
    if (ioctl_retry(fd, VIDIOC_REQBUFS, &request) < 0)
        goto cleanup;

    unsigned int count = request.count < BUFFER_COUNT
        ? request.count : BUFFER_COUNT;
    for (unsigned int index = 0; index < count; ++index) {
        struct v4l2_buffer buffer;
        struct v4l2_plane planes[VIDEO_MAX_PLANES];
        memset(&buffer, 0, sizeof(buffer));
        memset(planes, 0, sizeof(planes));
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        buffer.memory = V4L2_MEMORY_MMAP;
        buffer.index = index;
        buffer.length = 3;
        buffer.m.planes = planes;
        if (ioctl_retry(fd, VIDIOC_QUERYBUF, &buffer) < 0)
            goto cleanup;
        buffers[index].plane_count = buffer.length;
        for (unsigned int plane = 0; plane < buffer.length; ++plane) {
            buffers[index].lengths[plane] =
                buffer.m.planes[plane].length;
            buffers[index].planes[plane] =
                mmap(NULL, buffer.m.planes[plane].length,
                     PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                     buffer.m.planes[plane].m.mem_offset);
            if (buffers[index].planes[plane] == MAP_FAILED) {
                buffers[index].planes[plane] = NULL;
                goto cleanup;
            }
        }
        if (ioctl_retry(fd, VIDIOC_QBUF, &buffer) < 0)
            goto cleanup;
    }

    if (set_control(fd, V4L2_CID_IS_STREAM, 1) < 0)
        goto cleanup;
    int stream_type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (ioctl_retry(fd, VIDIOC_STREAMON, &stream_type) < 0)
        goto cleanup;
    stream_started = 1;

    rgb = malloc(width * height * 3);
    if (rgb == NULL)
        goto cleanup;

    unsigned int skipped = 0;
    unsigned int frame_number = 0;
    char header[64];
    for (;;) {
        if (stop_requested)
            break;
        if (time(NULL) >= idle_deadline)
            break;

        struct pollfd pollfd;
        memset(&pollfd, 0, sizeof(pollfd));
        pollfd.fd = fd;
        pollfd.events = POLLIN;
        int ready = poll(&pollfd, 1, 1000);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (ready == 0)
            continue;

        struct v4l2_buffer buffer;
        struct v4l2_plane dq_planes[VIDEO_MAX_PLANES];
        memset(&buffer, 0, sizeof(buffer));
        memset(dq_planes, 0, sizeof(dq_planes));
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        buffer.memory = V4L2_MEMORY_MMAP;
        buffer.length = 3;
        buffer.m.planes = dq_planes;
        if (ioctl_retry(fd, VIDIOC_DQBUF, &buffer) < 0)
            break;

        idle_deadline = time(NULL) + DEFAULT_IDLE_SECONDS;
        unsigned int bytes_used = dq_planes[0].bytesused;
        unsigned int nonzero = 0;
        unsigned char *plane0 =
            (unsigned char *)buffers[buffer.index].planes[0];
        if (plane0 != NULL) {
            unsigned int available =
                bytes_used > buffers[buffer.index].lengths[0]
                    ? buffers[buffer.index].lengths[0] : bytes_used;
            for (unsigned int i = 0; i < available; ++i) {
                if (plane0[i] != 0) ++nonzero;
            }
        }
        fprintf(stderr, "frame=%u bytesused=%u nonzero=%u/%u\n",
                frame_number, bytes_used, nonzero,
                bytes_used);
        if (skipped < skip) {
            ++skipped;
        } else {
            yuyv_to_rgb24(
                (const unsigned char *)buffers[buffer.index].planes[0],
                rgb, width, height);
            int frame_size = (int)(width * height * 3);
            int header_size = snprintf(header, sizeof(header),
                                       "%u %u %d\n",
                                       width, height, frame_size);
            write_all(STDOUT_FILENO, header, (size_t)header_size);
            write_all(STDOUT_FILENO, rgb, (size_t)frame_size);
            ++frame_number;
            skipped = 0;
        }
        if (ioctl_retry(fd, VIDIOC_QBUF, &buffer) < 0)
            break;
        if (stop_requested)
            break;
    }

cleanup:
    if (stream_started && fd >= 0) {
        set_control(fd, V4L2_CID_IS_STREAM, 0);
        int stream_type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        ioctl_retry(fd, VIDIOC_STREAMOFF, &stream_type);
    }
    free(rgb);
    for (unsigned int index = 0; index < BUFFER_COUNT; ++index) {
        for (unsigned int plane = 0; plane < buffers[index].plane_count;
             ++plane) {
            if (buffers[index].planes[plane] != NULL)
                munmap(buffers[index].planes[plane],
                       buffers[index].lengths[plane]);
        }
    }
    if (fd >= 0)
        close(fd);
    close(lock_fd);
    unlink(LOCK_PATH);
    return stop_requested ? 0 : 1;
}
