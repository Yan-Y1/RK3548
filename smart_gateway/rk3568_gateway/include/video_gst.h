#ifndef VIDEO_GST_H
#define VIDEO_GST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int  video_gst_init(int *argc, char ***argv);
int  video_gst_detect_camera(const char *preferred_dev);
int  video_gst_start_stream(const char *device, const char *pixel_format, bool use_test_src, int width, int height, int fps);
void video_gst_stop_stream(void);
int  video_gst_take_snapshot(const char *snapshot_dir, char *out_path, size_t max_len);
int  video_gst_toggle_record(const char *record_dir, bool start, char *out_path, size_t max_len);

/* 拷贝最新一帧 JPEG，返回帧字节数 (0 表示暂无帧) */
size_t video_gst_get_latest_frame(uint8_t *out_buf, size_t max_len, uint64_t *frame_seq);
bool   video_gst_is_streaming(void);
bool   video_gst_is_recording(void);
bool   video_gst_has_real_camera(void);
const char *video_gst_get_camera_device(void);
const char *video_gst_get_camera_name(void);

#endif /* VIDEO_GST_H */
