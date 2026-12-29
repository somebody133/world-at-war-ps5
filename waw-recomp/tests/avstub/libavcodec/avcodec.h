#pragma once
// As much of FFmpeg's interface as runtime/apu/xma.cpp uses, for
// tests/xma_ring_test.cpp, whose decoder makes a steady tone of any frame.
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>
#define AV_CODEC_FLAG2_SKIP_MANUAL 1
#define AV_INPUT_BUFFER_PADDING_SIZE 64
enum AVCodecID { AV_CODEC_ID_XMAFRAMES };
typedef struct AVChannelLayout { int nb_channels; } AVChannelLayout;
typedef struct AVCodec AVCodec;
typedef struct AVPacket { uint8_t* data; int size; } AVPacket;
typedef struct AVFrame { uint8_t* data[8]; } AVFrame;
typedef struct AVCodecContext { int sample_rate, flags2; AVChannelLayout ch_layout; } AVCodecContext;
AVPacket* av_packet_alloc(void);
AVFrame* av_frame_alloc(void);
const AVCodec* avcodec_find_decoder(enum AVCodecID id);
AVCodecContext* avcodec_alloc_context3(const AVCodec* codec);
void avcodec_free_context(AVCodecContext** context);
int avcodec_open2(AVCodecContext* context, const AVCodec* codec, void* options);
void avcodec_flush_buffers(AVCodecContext* context);
int avcodec_send_packet(AVCodecContext* context, const AVPacket* packet);
int avcodec_receive_frame(AVCodecContext* context, AVFrame* frame);
