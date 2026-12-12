#include "video_gst.h"
#include "logger.h"
#include <dirent.h>
#include <fcntl.h>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <linux/videodev2.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_JPEG_SIZE (1024 * 1024)
#define HLS_DIR       "./stream"
#define HLS_PLAYLIST  "./stream/stream.m3u8"

typedef enum {
    CAP_MODE_TEST = 0,
    CAP_MODE_MIPI_NV12,
    CAP_MODE_USB_MJPG,
    CAP_MODE_USB_RAW
} CaptureMode;

static GstElement *s_pipeline = NULL;
static GstElement *s_rec_pipeline = NULL;
static GstElement *s_rec_src = NULL;
static bool s_streaming = false;
static bool s_recording = false;

static pthread_mutex_t s_frame_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_rec_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t s_latest_jpeg[MAX_JPEG_SIZE];
static size_t s_latest_len = 0;
static uint64_t s_frame_seq = 0;

static char s_last_device[128] = "/dev/video0";
static char s_last_pixfmt[32] = "NV12";
static char s_cam_device[128] = "videotestsrc";
static char s_cam_name[192] = "未检测到摄像头，使用测试画面";
static char s_rec_file_path[320] = "";
static bool s_cam_online = false;
static CaptureMode s_cap_mode = CAP_MODE_TEST;
static int s_last_w = 640, s_last_h = 480, s_last_fps = 15;

static bool gst_has_factory(const char *name)
{
    GstElementFactory *f = gst_element_factory_find(name);
    if (f) {
        gst_object_unref(f);
        return true;
    }
    return false;
}

static const char *pick_jpeg_encoder(void)
{
    if (gst_has_factory("mppjpegenc")) {
        return "mppjpegenc";
    }
    return "jpegenc quality=80";
}

static bool build_hls_branch(char *out, size_t max_len)
{
    const char *enc = NULL;
    const char *sink = NULL;
    const char *parse = gst_has_factory("h264parse") ? "h264parse config-interval=-1 ! " : "";

    if (gst_has_factory("mpph264enc")) {
        enc = "video/x-raw,format=NV12 ! mpph264enc";
    } else if (gst_has_factory("x264enc")) {
        enc = "video/x-raw,format=I420 ! x264enc tune=zerolatency speed-preset=ultrafast bitrate=800 key-int-max=15";
    } else if (gst_has_factory("avenc_h264")) {
        enc = "video/x-raw,format=I420 ! avenc_h264";
    } else if (gst_has_factory("openh264enc")) {
        enc = "video/x-raw,format=I420 ! openh264enc";
    } else {
        return false;
    }

    if (gst_has_factory("hlssink2")) {
        sink = "hlssink2 target-duration=2 max-files=10 playlist-length=3 "
               "playlist-location=" HLS_PLAYLIST " location=" HLS_DIR "/segment_%05d.ts";
    } else if (gst_has_factory("mpegtsmux") && gst_has_factory("hlssink")) {
        sink = "mpegtsmux ! hlssink target-duration=2 max-files=10 playlist-length=3 "
               "playlist-location=" HLS_PLAYLIST " location=" HLS_DIR "/segment_%05d.ts";
    } else {
        return false;
    }

    snprintf(out, max_len, "%s ! %s%s", enc, parse, sink);
    return true;
}

static void clean_stream_dir(void)
{
    mkdir(HLS_DIR, 0755);
    DIR *dir = opendir(HLS_DIR);
    if (!dir) return;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        size_t len = strlen(ent->d_name);
        if ((len > 5 && strcmp(ent->d_name + len - 5, ".m3u8") == 0) ||
            (len > 3 && strcmp(ent->d_name + len - 3, ".ts") == 0)) {
            char fpath[512];
            snprintf(fpath, sizeof(fpath), "%s/%s", HLS_DIR, ent->d_name);
            unlink(fpath);
        }
    }
    closedir(dir);
}

static void read_sysfs_line(const char *path, char *out, size_t max_len)
{
    FILE *fp = fopen(path, "r");
    out[0] = '\0';
    if (!fp) return;
    if (fgets(out, (int)max_len, fp)) {
        size_t len = strlen(out);
        while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
            out[--len] = '\0';
        }
    }
    fclose(fp);
}

static bool has_active_csi_sensor_subdev(char *sensor_name, size_t max_len)
{
    DIR *dir = opendir("/sys/class/video4linux");
    if (!dir) return false;
    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "v4l-subdev", 10) != 0) continue;
        char path[256], name[128];
        snprintf(path, sizeof(path), "/sys/class/video4linux/%s/name", ent->d_name);
        read_sysfs_line(path, name, sizeof(name));
        if (!name[0]) continue;
        if (strstr(name, "rkisp-") || strstr(name, "rockchip-csi")) continue;
        if (sensor_name && max_len > 0) {
            snprintf(sensor_name, max_len, "%s", name);
        }
        found = true;
        break;
    }
    closedir(dir);
    return found;
}

static bool probe_v4l2_capture(const char *dev, char *card_out, size_t card_len, bool *is_usb)
{
    int fd = open(dev, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        fd = open(dev, O_RDONLY | O_NONBLOCK);
    }
    if (fd < 0) return false;

    struct v4l2_capability cap;
    memset(&cap, 0, sizeof(cap));
    int rc = ioctl(fd, VIDIOC_QUERYCAP, &cap);
    close(fd);
    if (rc < 0) return false;

    unsigned int caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_CAPTURE_MPLANE))) {
        return false;
    }

    if (card_out && card_len > 0) {
        snprintf(card_out, card_len, "%s", (const char *)cap.card);
    }
    if (is_usb) {
        *is_usb = (strstr((const char *)cap.driver, "uvcvideo") != NULL ||
                   strstr((const char *)cap.bus_info, "usb-") != NULL);
    }
    return true;
}

static bool probe_gst_source(const char *pipeline_prefix)
{
    char cmd[640];
    /* 若以 v4l2src 开头，注入 num-buffers=2，防止实机摄像头就绪后持续推流阻塞主进程 */
    if (strncmp(pipeline_prefix, "v4l2src ", 8) == 0) {
        snprintf(cmd, sizeof(cmd),
                 "timeout 5 gst-launch-1.0 -q v4l2src num-buffers=2 %s ! fakesink >/dev/null 2>&1",
                 pipeline_prefix + 8);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "timeout 5 gst-launch-1.0 -q %s ! fakesink >/dev/null 2>&1",
                 pipeline_prefix);
    }
    return (system(cmd) == 0);
}

static void build_capture_prefix(char *out, size_t max_len, CaptureMode mode, const char *dev, const char *pixfmt, int w, int h, int fps)
{
    if (mode == CAP_MODE_MIPI_NV12) {
        const char *fmt = (pixfmt && strcmp(pixfmt, "auto") != 0 && pixfmt[0]) ? pixfmt : "NV12";
        snprintf(out, max_len,
                 "v4l2src device=%s ! video/x-raw,format=%s,width=%d,height=%d,framerate=%d/1 ! videoconvert",
                 dev, fmt, w, h, fps);
    } else if (mode == CAP_MODE_USB_MJPG) {
        snprintf(out, max_len,
                 "v4l2src device=%s ! image/jpeg,width=%d,height=%d ! jpegdec ! videoconvert",
                 dev, w, h);
    } else if (mode == CAP_MODE_USB_RAW) {
        snprintf(out, max_len,
                 "v4l2src device=%s ! videoconvert ! videoscale ! video/x-raw,format=NV12,width=%d,height=%d",
                 dev, w, h);
    } else {
        snprintf(out, max_len,
                 "videotestsrc is-live=true pattern=ball ! "
                 "video/x-raw,format=NV12,width=%d,height=%d,framerate=%d/1 ! videoconvert",
                 w, h, fps);
    }
}

int video_gst_detect_camera(const char *preferred_dev)
{
    char dev[128], node_name[128], card[128], sensor_subdev[128] = "";
    char probe_prefix[256];
    bool csi_sensor_ready = has_active_csi_sensor_subdev(sensor_subdev, sizeof(sensor_subdev));

    /* 1. 优先扫描 USB UVC 摄像头（接入后通常挂载为 /dev/video9 或更高节点） */
    for (int i = 0; i < 32; i++) {
        char sys_name_path[256];
        snprintf(dev, sizeof(dev), "/dev/video%d", i);
        if (access(dev, F_OK) != 0) continue;

        snprintf(sys_name_path, sizeof(sys_name_path), "/sys/class/video4linux/video%d/name", i);
        read_sysfs_line(sys_name_path, node_name, sizeof(node_name));
        if (strstr(node_name, "rkisp") || strstr(node_name, "rkv")) continue;

        bool is_usb = false;
        if (!probe_v4l2_capture(dev, card, sizeof(card), &is_usb)) continue;
        if (!is_usb) continue;

        build_capture_prefix(probe_prefix, sizeof(probe_prefix), CAP_MODE_USB_MJPG, dev, "MJPG", s_last_w, s_last_h, s_last_fps);
        if (gst_has_factory("jpegdec") && probe_gst_source(probe_prefix)) {
            s_cap_mode = CAP_MODE_USB_MJPG;
            s_cam_online = true;
            snprintf(s_cam_device, sizeof(s_cam_device), "%s", dev);
            snprintf(s_cam_name, sizeof(s_cam_name), "USB摄像头: %s (MJPG)", card[0] ? card : node_name);
            logger_log("INFO", "Detected %s at %s", s_cam_name, s_cam_device);
            return 0;
        }

        build_capture_prefix(probe_prefix, sizeof(probe_prefix), CAP_MODE_USB_RAW, dev, "auto", s_last_w, s_last_h, s_last_fps);
        if (probe_gst_source(probe_prefix)) {
            s_cap_mode = CAP_MODE_USB_RAW;
            s_cam_online = true;
            snprintf(s_cam_device, sizeof(s_cam_device), "%s", dev);
            snprintf(s_cam_name, sizeof(s_cam_name), "USB摄像头: %s (RAW)", card[0] ? card : node_name);
            logger_log("INFO", "Detected %s at %s", s_cam_name, s_cam_device);
            return 0;
        }
    }

    /* 2. 检查板载 MIPI-CSI 摄像头 (rkisp_mainpath，仅在传感器 subdev 已绑定或探测成功时启用) */
    const char *mipi_dev = (preferred_dev && preferred_dev[0]) ? preferred_dev : "/dev/video0";
    if (csi_sensor_ready && access(mipi_dev, F_OK) == 0) {
        build_capture_prefix(probe_prefix, sizeof(probe_prefix), CAP_MODE_MIPI_NV12, mipi_dev, s_last_pixfmt, s_last_w, s_last_h, s_last_fps);
        if (probe_gst_source(probe_prefix)) {
            s_cap_mode = CAP_MODE_MIPI_NV12;
            s_cam_online = true;
            snprintf(s_cam_device, sizeof(s_cam_device), "%s", mipi_dev);
            snprintf(s_cam_name, sizeof(s_cam_name), "MIPI摄像头: %s", sensor_subdev[0] ? sensor_subdev : "rkisp_mainpath");
            logger_log("INFO", "Detected %s at %s", s_cam_name, s_cam_device);
            return 0;
        }
    }

    /* 3. 无真实物理摄像头响应时降级为 videotestsrc，并明确上报诊断原因 */
    s_cap_mode = CAP_MODE_TEST;
    s_cam_online = false;
    snprintf(s_cam_device, sizeof(s_cam_device), "videotestsrc");
    snprintf(s_cam_name, sizeof(s_cam_name), "未检测到物理摄像头(MIPI无传感器响应/无USB摄像头)，使用测试画面");
    logger_log("WARN", "%s", s_cam_name);
    return -1;
}

static GstFlowReturn on_new_sample(GstElement *sink, gpointer user_data)
{
    GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(sink));
    (void)user_data;
    if (!sample) {
        return GST_FLOW_OK;
    }

    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (buffer) {
        GstMapInfo map;
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            if (map.size > 0 && map.size <= MAX_JPEG_SIZE) {
                pthread_mutex_lock(&s_frame_lock);
                memcpy(s_latest_jpeg, map.data, map.size);
                s_latest_len = map.size;
                s_frame_seq++;
                pthread_mutex_unlock(&s_frame_lock);

                pthread_mutex_lock(&s_rec_lock);
                if (s_recording && s_rec_src) {
                    GstBuffer *rec_buf = gst_buffer_new_allocate(NULL, map.size, NULL);
                    if (rec_buf) {
                        gst_buffer_fill(rec_buf, 0, map.data, map.size);
                        gst_app_src_push_buffer(GST_APP_SRC(s_rec_src), rec_buf);
                    }
                }
                pthread_mutex_unlock(&s_rec_lock);
            }
            gst_buffer_unmap(buffer, &map);
        }
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

int video_gst_init(int *argc, char ***argv)
{
    gst_init(argc, argv);
    video_gst_detect_camera(s_last_device);
    logger_log("INFO", "GStreamer initialized (encoder=%s, cam=%s)", pick_jpeg_encoder(), s_cam_device);
    return 0;
}

int video_gst_start_stream(const char *device, const char *pixel_format, bool use_test_src, int width, int height, int fps)
{
    char prefix[256];
    char hls_branch[384];
    char desc[1024];
    GError *err = NULL;
    GstElement *sink = NULL;
    CaptureMode mode = CAP_MODE_TEST;
    bool hls_enabled = false;

    if (s_streaming) {
        return 0;
    }

    snprintf(s_last_device, sizeof(s_last_device), "%s", device ? device : "/dev/video0");
    snprintf(s_last_pixfmt, sizeof(s_last_pixfmt), "%s", (pixel_format && pixel_format[0]) ? pixel_format : "NV12");
    s_last_w = width > 0 ? width : 640;
    s_last_h = height > 0 ? height : 480;
    s_last_fps = fps > 0 ? fps : 15;

    if (!use_test_src) {
        video_gst_detect_camera(s_last_device);
        mode = s_cap_mode;
    } else {
        s_cap_mode = CAP_MODE_TEST;
        s_cam_online = false;
        snprintf(s_cam_device, sizeof(s_cam_device), "videotestsrc");
        snprintf(s_cam_name, sizeof(s_cam_name), "配置为测试视频源 (videotestsrc)");
        mode = CAP_MODE_TEST;
    }

    clean_stream_dir();
    build_capture_prefix(prefix, sizeof(prefix), mode, s_cam_device, s_last_pixfmt, s_last_w, s_last_h, s_last_fps);

    if (build_hls_branch(hls_branch, sizeof(hls_branch))) {
        snprintf(desc, sizeof(desc),
                 "%s ! tee name=t "
                 "t. ! queue max-size-buffers=2 leaky=downstream ! %s ! appsink name=mjpeg_sink emit-signals=true max-buffers=2 drop=true sync=false "
                 "t. ! queue max-size-buffers=2 leaky=downstream ! videoconvert ! %s",
                 prefix, pick_jpeg_encoder(), hls_branch);
        s_pipeline = gst_parse_launch(desc, &err);
        if (s_pipeline && !err) {
            hls_enabled = true;
        } else {
            logger_log("WARN", "HLS pipeline failed (%s), falling back to MJPEG-only", err ? err->message : "unknown");
            if (err) {
                g_error_free(err);
                err = NULL;
            }
            if (s_pipeline) {
                gst_object_unref(s_pipeline);
                s_pipeline = NULL;
            }
        }
    }

    if (!s_pipeline) {
        snprintf(desc, sizeof(desc),
                 "%s ! %s ! appsink name=mjpeg_sink emit-signals=true max-buffers=2 drop=true sync=false",
                 prefix, pick_jpeg_encoder());
        s_pipeline = gst_parse_launch(desc, &err);
        if (!s_pipeline || err) {
            logger_log("ERR", "GStreamer start failed: %s", err ? err->message : "unknown");
            if (err) g_error_free(err);
            if (s_pipeline) {
                gst_object_unref(s_pipeline);
                s_pipeline = NULL;
            }
            return -1;
        }
    }

    sink = gst_bin_get_by_name(GST_BIN(s_pipeline), "mjpeg_sink");
    if (sink) {
        g_signal_connect(sink, "new-sample", G_CALLBACK(on_new_sample), NULL);
        gst_object_unref(sink);
    }

    if (gst_element_set_state(s_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        logger_log("ERR", "GStreamer pipeline failed to enter PLAYING state");
        gst_element_set_state(s_pipeline, GST_STATE_NULL);
        gst_object_unref(s_pipeline);
        s_pipeline = NULL;
        return -1;
    }
    s_streaming = true;

    if (hls_enabled) {
        int wait_cnt;
        for (wait_cnt = 0; wait_cnt < 40; wait_cnt++) {
            if (access(HLS_PLAYLIST, F_OK) == 0) {
                break;
            }
            usleep(100000);
        }
    }

    logger_log("INFO", "GStreamer video stream started (src=%s name=\"%s\" %dx%d@%dfps hls=%s)",
               s_cam_device, s_cam_name, s_last_w, s_last_h, s_last_fps, hls_enabled ? "on" : "off");
    return 0;
}

void video_gst_stop_stream(void)
{
    if (s_recording) {
        video_gst_toggle_record("./records", false, NULL, 0);
    }
    if (s_pipeline) {
        gst_element_set_state(s_pipeline, GST_STATE_NULL);
        gst_object_unref(s_pipeline);
        s_pipeline = NULL;
    }
    s_streaming = false;
    clean_stream_dir();
    logger_log("INFO", "GStreamer video stream stopped");
}

int video_gst_take_snapshot(const char *snapshot_dir, char *out_path, size_t max_len)
{
    time_t now = time(NULL);
    struct tm tm_now;
    char path[320];
    FILE *fp;
    uint8_t *buf;
    size_t len = 0;

    pthread_mutex_lock(&s_frame_lock);
    len = s_latest_len;
    pthread_mutex_unlock(&s_frame_lock);

    if (len == 0) {
        logger_log("WARN", "Snapshot failed: no video frame available (start stream first)");
        return -1;
    }

    buf = (uint8_t *)malloc(len);
    if (!buf) return -1;

    pthread_mutex_lock(&s_frame_lock);
    len = s_latest_len;
    if (len > 0) memcpy(buf, s_latest_jpeg, len);
    pthread_mutex_unlock(&s_frame_lock);

    localtime_r(&now, &tm_now);
    snprintf(path, sizeof(path), "%s/snap_%04d%02d%02d_%02d%02d%02d.jpg",
             snapshot_dir ? snapshot_dir : "./snapshots",
             tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
             tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);

    fp = fopen(path, "wb");
    if (!fp) {
        free(buf);
        logger_log("ERR", "Snapshot open file failed: %s", path);
        return -1;
    }
    fwrite(buf, 1, len, fp);
    fclose(fp);
    free(buf);

    if (out_path && max_len > 0) {
        snprintf(out_path, max_len, "%s", path);
    }
    logger_log("INFO", "Snapshot saved: %s (%zu bytes)", path, len);
    return 0;
}

int video_gst_toggle_record(const char *record_dir, bool start, char *out_path, size_t max_len)
{
    if (!start) {
        GstElement *src_to_eos = NULL;
        pthread_mutex_lock(&s_rec_lock);
        s_recording = false;
        src_to_eos = s_rec_src;
        s_rec_src = NULL;
        pthread_mutex_unlock(&s_rec_lock);

        if (src_to_eos) {
            gst_app_src_end_of_stream(GST_APP_SRC(src_to_eos));
            gst_object_unref(src_to_eos);
        }

        if (s_rec_pipeline) {
            GstBus *bus = gst_element_get_bus(s_rec_pipeline);
            if (bus) {
                GstMessage *msg = gst_bus_timed_pop_filtered(
                    bus, 2 * GST_SECOND, (GstMessageType)(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
                if (msg) gst_message_unref(msg);
                gst_object_unref(bus);
            }
            gst_element_set_state(s_rec_pipeline, GST_STATE_NULL);
            gst_object_unref(s_rec_pipeline);
            s_rec_pipeline = NULL;
        }
        if (out_path && max_len > 0 && s_rec_file_path[0]) {
            snprintf(out_path, max_len, "%s", s_rec_file_path);
        }
        logger_log("INFO", "GStreamer video recording stopped (%s)", s_rec_file_path);
        return 0;
    }

    if (s_recording) {
        if (out_path && max_len > 0 && s_rec_file_path[0]) {
            snprintf(out_path, max_len, "%s", s_rec_file_path);
        }
        return 0;
    }
    if (!s_streaming) {
        logger_log("WARN", "Record failed: start video stream first");
        return -1;
    }

    time_t now = time(NULL);
    struct tm tm_now;
    char path[320];
    char desc[512];
    const char *mux = NULL;
    const char *ext = NULL;
    const char *jparse = gst_has_factory("jpegparse") ? "jpegparse ! " : "";
    GError *err = NULL;

    if (gst_has_factory("avimux")) {
        mux = "avimux";
        ext = "avi";
    } else if (gst_has_factory("matroskamux")) {
        mux = "matroskamux";
        ext = "mkv";
    } else {
        logger_log("ERR", "Record failed: neither avimux nor matroskamux found");
        return -1;
    }

    localtime_r(&now, &tm_now);
    snprintf(path, sizeof(path), "%s/rec_%04d%02d%02d_%02d%02d%02d.%s",
             record_dir ? record_dir : "./records",
             tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
             tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, ext);

    snprintf(desc, sizeof(desc),
             "appsrc name=rec_src is-live=true do-timestamp=true format=time "
             "caps=\"image/jpeg,width=%d,height=%d,framerate=%d/1\" ! %s%s ! filesink location=\"%s\"",
             s_last_w, s_last_h, s_last_fps, jparse, mux, path);

    s_rec_pipeline = gst_parse_launch(desc, &err);
    if (!s_rec_pipeline || err) {
        logger_log("ERR", "GStreamer record start failed: %s", err ? err->message : "unknown");
        if (err) g_error_free(err);
        if (s_rec_pipeline) {
            gst_object_unref(s_rec_pipeline);
            s_rec_pipeline = NULL;
        }
        return -1;
    }

    GstElement *src = gst_bin_get_by_name(GST_BIN(s_rec_pipeline), "rec_src");
    gst_element_set_state(s_rec_pipeline, GST_STATE_PLAYING);

    /* 立即推入当前最新实时帧，避免短时间录制出现 0 字节文件 */
    pthread_mutex_lock(&s_frame_lock);
    if (src && s_latest_len > 0) {
        GstBuffer *first_buf = gst_buffer_new_allocate(NULL, s_latest_len, NULL);
        if (first_buf) {
            gst_buffer_fill(first_buf, 0, s_latest_jpeg, s_latest_len);
            gst_app_src_push_buffer(GST_APP_SRC(src), first_buf);
        }
    }
    pthread_mutex_unlock(&s_frame_lock);

    pthread_mutex_lock(&s_rec_lock);
    s_rec_src = src;
    s_recording = (s_rec_src != NULL);
    snprintf(s_rec_file_path, sizeof(s_rec_file_path), "%s", path);
    pthread_mutex_unlock(&s_rec_lock);

    if (out_path && max_len > 0) {
        snprintf(out_path, max_len, "%s", path);
    }
    logger_log("INFO", "GStreamer recording started: %s (src=%s)", path, s_cam_device);
    return 0;
}

size_t video_gst_get_latest_frame(uint8_t *out_buf, size_t max_len, uint64_t *frame_seq)
{
    size_t n = 0;
    pthread_mutex_lock(&s_frame_lock);
    if (s_latest_len > 0 && s_latest_len <= max_len) {
        if (!frame_seq || *frame_seq != s_frame_seq) {
            memcpy(out_buf, s_latest_jpeg, s_latest_len);
            n = s_latest_len;
            if (frame_seq) *frame_seq = s_frame_seq;
        }
    }
    pthread_mutex_unlock(&s_frame_lock);
    return n;
}

bool video_gst_is_streaming(void) { return s_streaming; }
bool video_gst_is_recording(void) { return s_recording; }
bool video_gst_has_real_camera(void) { return s_cam_online; }
const char *video_gst_get_camera_device(void) { return s_cam_device; }
const char *video_gst_get_camera_name(void) { return s_cam_name; }
