#include "media.hpp"

extern "C" {
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace cf {

namespace {

std::string avError(int err) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof buf);
    return std::string(buf);
}

} // namespace

bool probeMedia(const std::string& path, MediaInfo& out, std::string* error) {
    AVFormatContext* fmt = nullptr;
    const int rc = avformat_open_input(&fmt, path.c_str(), nullptr, nullptr);
    if (rc < 0) {
        if (error) *error = "cannot open " + path + ": " + avError(rc);
        return false;
    }
    const int infoRc = avformat_find_stream_info(fmt, nullptr);
    if (infoRc < 0) {
        if (error) *error = "cannot read stream information from " + path + ": " + avError(infoRc);
        avformat_close_input(&fmt);
        return false;
    }

    out = MediaInfo();
    if (fmt->duration > 0) out.durationMs = fmt->duration / (AV_TIME_BASE / 1000);

    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        AVStream* st = fmt->streams[i];
        const AVCodecParameters* par = st->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO && !out.hasVideo) {
            out.hasVideo = true;
            out.width = par->width;
            out.height = par->height;
            const AVCodecDescriptor* d = avcodec_descriptor_get(par->codec_id);
            out.videoCodec = d ? d->name : "unknown";
            const AVRational rate = av_guess_frame_rate(fmt, st, nullptr);
            if (rate.num > 0 && rate.den > 0) out.fps = double(rate.num) / double(rate.den);
            if (out.durationMs == 0 && st->duration > 0)
                out.durationMs = av_rescale_q(st->duration, st->time_base, AVRational{1, 1000});
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO && !out.hasAudio) {
            out.hasAudio = true;
            const AVCodecDescriptor* d = avcodec_descriptor_get(par->codec_id);
            out.audioCodec = d ? d->name : "unknown";
            out.sampleRate = par->sample_rate;
            out.channels = par->ch_layout.nb_channels;
        }
    }

    avformat_close_input(&fmt);

    if (!out.hasVideo) {
        if (error) *error = path + " has no video stream";
        return false;
    }
    if (out.width <= 0 || out.height <= 0) {
        if (error) *error = path + " reports no frame size";
        return false;
    }
    if (out.fps <= 0.0) {
        if (error) *error = path + " reports no frame rate";
        return false;
    }
    return true;
}

} // namespace cf
