#define _FILE_OFFSET_BITS 32
#define _TIME_BITS 32

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define V4L2_CID_CAPTURE 0x009a092e
#define V4L2_CID_IS_S_STREAM 0x009a100e
#define FIMC_INPUT_BASE 0x20000000
#define BUFFER_COUNT 4

struct mapped_buffer {
    void *address[VIDEO_MAX_PLANES];
    size_t length[VIDEO_MAX_PLANES];
    unsigned int plane_count;
};

static int camera_ioctl(int fd, unsigned long request, void *argument,
                        const char *description)
{
    int result;
    printf("ioctl: %s", description);
    fflush(stdout);
    do {
        result = ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        printf(" -> rc=%d errno=%d (%s)\n",
               result, errno, strerror(errno));
    } else {
        printf(" -> rc=%d\n", result);
    }
    fflush(stdout);
    return result;
}

static int set_control(int fd, __u32 id, __s32 value)
{
    struct v4l2_control control;
    char description[128];
    memset(&control, 0, sizeof(control));
    control.id = id;
    control.value = value;
    snprintf(description, sizeof(description),
             "VIDIOC_S_CTRL id=0x%08x value=%d", id, value);
    return camera_ioctl(fd, VIDIOC_S_CTRL, &control, description);
}

static void clamp_store_ppm(FILE *output, const unsigned char *yuyv,
                            unsigned int width, unsigned int height)
{
    for (unsigned int y = 0; y < height; ++y) {
        for (unsigned int x = 0; x < width; ++x) {
            unsigned int pair = y * width + x;
            unsigned int offset = ((pair / 2) * 4);
            int Y = yuyv[offset + ((pair & 1) ? 2 : 0)];
            int U = yuyv[offset + 1];
            int V = yuyv[offset + 3];
            int r = (298 * (Y - 16) + 409 * (V - 128) + 128) >> 8;
            int g = (298 * (Y - 16) - 100 * (U - 128)
                     - 208 * (V - 128) + 128) >> 8;
            int b = (298 * (Y - 16) + 516 * (U - 128) + 128) >> 8;
            r = r < 0 ? 0 : (r > 255 ? 255 : r);
            g = g < 0 ? 0 : (g > 255 ? 255 : g);
            b = b < 0 ? 0 : (b > 255 ? 255 : b);
            fputc(r, output);
            fputc(g, output);
            fputc(b, output);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        fprintf(stderr,
                "usage: cam-grab DEVICE SENSOR_ID WIDTHxHEIGHT OUTPUT.ppm\n");
        return 2;
    }

    const char *device = argv[1];
    unsigned int sensor = (unsigned int)strtoul(argv[2], NULL, 0);
    unsigned int width = 640;
    unsigned int height = 480;
    if (sscanf(argv[3], "%ux%u", &width, &height) != 2) {
        fprintf(stderr, "invalid size: %s\n", argv[3]);
        return 2;
    }

    int fd = -1;
    int stream_started = 0;
    int input = (int)(FIMC_INPUT_BASE | sensor);
    struct mapped_buffer buffers[BUFFER_COUNT];
    FILE *ppm = NULL;
    int result = 1;
    memset(buffers, 0, sizeof(buffers));

    fd = open(device, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "open %s: %s\n", device, strerror(errno));
        goto cleanup;
    }
    printf("open: %s fd=%d\n", device, fd);
    fflush(stdout);

    if (camera_ioctl(fd, VIDIOC_S_INPUT, &input,
                     "VIDIOC_S_INPUT 0x200000|sensor") < 0)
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
    if (camera_ioctl(fd, VIDIOC_S_FMT, &format,
                     "VIDIOC_S_FMT YUYV 640x480") < 0)
        goto cleanup;

    struct v4l2_streamparm streamparm;
    memset(&streamparm, 0, sizeof(streamparm));
    streamparm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    streamparm.parm.capture.timeperframe.numerator = 1;
    streamparm.parm.capture.timeperframe.denominator = 30;
    if (camera_ioctl(fd, VIDIOC_S_PARM, &streamparm,
                     "VIDIOC_S_PARM 30fps") < 0)
        goto cleanup;

    struct v4l2_requestbuffers request;
    memset(&request, 0, sizeof(request));
    request.count = BUFFER_COUNT;
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    request.memory = V4L2_MEMORY_MMAP;
    if (camera_ioctl(fd, VIDIOC_REQBUFS, &request,
                     "VIDIOC_REQBUFS MMAP count=4") < 0)
        goto cleanup;
    if (request.count < 1) {
        fprintf(stderr, "REQBUFS returned count 0\n");
        goto cleanup;
    }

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
        char description[128];
        snprintf(description, sizeof(description), "VIDIOC_QUERYBUF index=%u",
                 index);
        if (camera_ioctl(fd, VIDIOC_QUERYBUF, &buffer, description) < 0)
            goto cleanup;
        buffers[index].plane_count = buffer.length;
        for (unsigned int plane = 0; plane < buffer.length; ++plane) {
            buffers[index].length[plane] =
                buffer.m.planes[plane].length;
            buffers[index].address[plane] =
                mmap(NULL, buffer.m.planes[plane].length,
                     PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                     buffer.m.planes[plane].m.mem_offset);
            if (buffers[index].address[plane] == MAP_FAILED) {
                buffers[index].address[plane] = NULL;
                fprintf(stderr, "mmap index=%u plane=%u: %s\n",
                        index, plane, strerror(errno));
                goto cleanup;
            }
        }
        snprintf(description, sizeof(description), "VIDIOC_QBUF index=%u",
                 index);
        if (camera_ioctl(fd, VIDIOC_QBUF, &buffer, description) < 0)
            goto cleanup;
    }

    if (set_control(fd, V4L2_CID_IS_S_STREAM, 1) < 0)
        goto cleanup;
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (camera_ioctl(fd, VIDIOC_STREAMON, &type,
                     "VIDIOC_STREAMON") < 0)
        goto cleanup;
    stream_started = 1;

    struct pollfd pollfd;
    memset(&pollfd, 0, sizeof(pollfd));
    pollfd.fd = fd;
    pollfd.events = POLLIN;
    int ready = poll(&pollfd, 1, 5000);
    if (ready < 0) {
        fprintf(stderr, "poll: %s\n", strerror(errno));
        goto cleanup;
    }
    if (ready == 0) {
        fprintf(stderr, "poll: timeout after 5 seconds\n");
        goto cleanup;
    }

    struct v4l2_buffer buffer;
    memset(&buffer, 0, sizeof(buffer));
    struct v4l2_plane dq_planes[VIDEO_MAX_PLANES];
    memset(dq_planes, 0, sizeof(dq_planes));
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    buffer.memory = V4L2_MEMORY_MMAP;
    buffer.length = 3;
    buffer.m.planes = dq_planes;
    if (camera_ioctl(fd, VIDIOC_DQBUF, &buffer,
                     "VIDIOC_DQBUF first frame") < 0)
        goto cleanup;

    ppm = fopen(argv[4], "wb");
    if (ppm == NULL) {
        fprintf(stderr, "open %s: %s\n", argv[4], strerror(errno));
        goto cleanup;
    }
    fprintf(ppm, "P6\n%u %u\n255\n", width, height);
    clamp_store_ppm(ppm,
                    (const unsigned char *)buffers[buffer.index].address[0],
                    width, height);
    fclose(ppm);
    ppm = NULL;
    printf("frame: index=%u bytesused=%u output=%s\n",
           buffer.index, buffer.bytesused, argv[4]);
    fflush(stdout);
    result = 0;

cleanup:
    if (stream_started && fd >= 0) {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        set_control(fd, V4L2_CID_IS_S_STREAM, 0);
        camera_ioctl(fd, VIDIOC_STREAMOFF, &type,
                     "VIDIOC_STREAMOFF cleanup");
    }
    if (ppm != NULL)
        fclose(ppm);
    for (unsigned int index = 0; index < BUFFER_COUNT; ++index) {
        for (unsigned int plane = 0;
             plane < buffers[index].plane_count;
             ++plane) {
            if (buffers[index].address[plane] != NULL)
                munmap(buffers[index].address[plane],
                       buffers[index].length[plane]);
        }
    }
    if (fd >= 0)
        close(fd);
    printf("cleanup: complete result=%d\n", result);
    fflush(stdout);
    return result;
}
