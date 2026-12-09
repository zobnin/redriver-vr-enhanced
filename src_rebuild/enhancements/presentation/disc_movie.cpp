#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>
#include "port_log.h"
#include <GLES3/gl3.h>
#include <SDL.h>
#include <AL/al.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}
#include "game_host.h"
#include "drive.h"
#include "ride_menu.h"
#include "disc_media.h"
#include "disc/media.h"
#include "driver2.h"
#include "C/fmvplay.h"
#include "C/pres.h"
#include "C/sound.h"
#include "C/state.h"
#include "C/system.h"

// PsyCross resolves the configured CUE to its BIN when opening the CD.
extern char g_cdImageBinaryFileName[];

namespace {
constexpr int rawSector = 2352;
constexpr int sectorsPerSecond = 150; // Driver 2 streams movies at double CD speed.
// The longest credit lines need more than 320 pixels in the game font.
constexpr int creditsWidth = driveHudWidth * 2;
constexpr int creditsHeight = driveHudHeight * 2;

bool discExtent(const char* path, long long& begin, int& sectors) {
    CdlFILE file{};
    if (!g_cdImageBinaryFileName[0] || !CdSearchFile(&file, const_cast<char*>(path)) || !file.size) return false;
    begin = static_cast<long long>(CdPosToInt(&file.pos)) * rawSector;
    sectors = (file.size + 2047LL) / 2048;
    return true;
}

bool movieExtent(int number, long long& begin, int& sectors) {
    char path[128];
    snprintf(path, sizeof(path), "\\%sFMV\\%d\\RENDER%d.STR;1", gDataFolder, number / 10, number);
    return discExtent(path, begin, sectors);
}

std::string secondDisc;
std::string movieSource(int number) {
    char path[128];
    if (number >= 128) {
        snprintf(path, sizeof(path), "%sD1PACK1/FMV/RENDER%d.STR", gDataFolder, number - 128);
        FS_FixPathSlashes(path);
        return path;
    }
    snprintf(path, sizeof(path), "%sFMV/%d/RENDER%d.STR", gDataFolder, number / 10, number);
    std::replace(path, path + strlen(path), '\\', '/');
    if (FILE* fp = fopen(path, "rb")) {
        fclose(fp);
        return path;
    }
    const std::string converted = std::string(path) + "[0].avi";
    long long begin;
    int sectors;
    if (!movieExtent(number, begin, sectors)) {
        // Older REDRIVER2 installations kept jPSXdec's MJPEG/PCM conversion.
        if (FILE* fp = fopen(converted.c_str(), "rb")) {
            fclose(fp);
            return converted;
        }
        return {};
    }
    const long long end = begin + static_cast<long long>(sectors) * rawSector;
    char range[96];
    snprintf(range, sizeof(range), "subfile,,start,%lld,end,%lld,,:", begin, end);
    return std::string(range) + g_cdImageBinaryFileName;
}

bool dataOnlyTrack() {
    static std::string checked;
    static bool dataOnly = false;
    if (checked != g_cdImageBinaryFileName) {
        checked = g_cdImageBinaryFileName;
        dataOnly = false;
        if (FILE* fp = fopen(checked.c_str(), "rb")) {
            char marker[sizeof(driver2DataOnlyMarker)];
            dataOnly = !fseek(fp, driver2DataOnlyMarkerOffset, SEEK_SET) &&
                       fread(marker, 1, sizeof(marker), fp) == sizeof(marker) &&
                       !memcmp(marker, driver2DataOnlyMarker, sizeof(marker));
            fclose(fp);
        }
    }
    return dataOnly;
}

struct Caption {
    unsigned short first, last, x, y, style, line;
    char text[32];
};
static_assert(sizeof(Caption) == 44);

struct Picture {
    int frame;
    double time;
    std::vector<unsigned char> rgba;
};

bool appendPCM(std::vector<int16_t>& pcm, const AVFrame* frame, float gain) {
    const int channels = frame->ch_layout.nb_channels;
    if ((channels != 1 && channels != 2) ||
        (frame->format != AV_SAMPLE_FMT_S16P && frame->format != AV_SAMPLE_FMT_S16)) return false;
    const size_t offset = pcm.size();
    pcm.resize(offset + frame->nb_samples * channels);
    for (int c = 0; c < channels; ++c) {
        const bool planar = frame->format == AV_SAMPLE_FMT_S16P;
        const auto* samples = reinterpret_cast<const int16_t*>(frame->extended_data[planar ? c : 0]);
        for (int i = 0; i < frame->nb_samples; ++i)
            pcm[offset + i * channels + c] = static_cast<int16_t>(samples[planar ? i : i * channels + c] * gain);
    }
    return true;
}

struct DiscMovie final : GameMovie {
    AVFormatContext* file{};
    AVCodecContext *video{}, *audio{};
    AVFrame* decoded = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    SwsContext* color{};
    SDL_AudioDeviceID speaker{};
    GLuint texture{}, sourceFbo{};
    int width{}, height{}, pictures{}, displayed{}, soundSamples{};
    double elapsed{};
    Uint64 previous{};
    bool eof{}, done{}, failed{}, audioRunning{}, converted{};
    bool credits{};
    int recapFrames{};
    std::deque<Picture> queued;
    std::vector<int16_t> pcm;
    std::vector<Caption> captions;
    ~DiscMovie() {
        if (credits) FreeCredits();
        if (speaker) SDL_CloseAudioDevice(speaker);
        glDeleteFramebuffers(1, &sourceFbo);
        glDeleteTextures(1, &texture);
        sws_freeContext(color);
        avcodec_free_context(&video);
        avcodec_free_context(&audio);
        av_frame_free(&decoded);
        av_packet_free(&packet);
        avformat_close_input(&file);
    }

    bool open(const RENDER_ARG& arg, bool subtitles) {
        const auto path = movieSource(arg.render);
        converted = path.size() >= 4 && path.compare(path.size() - 4, 4, ".avi") == 0;
        const AVInputFormat* str = av_find_input_format(converted ? "avi" : "psxstr");
        if (path.empty() || !packet || !decoded || !str) return false;
        const int status = avformat_open_input(&file, path.c_str(), str, nullptr);
        if (status < 0) {
            char reason[AV_ERROR_MAX_STRING_SIZE];
            av_strerror(status, reason, sizeof(reason));
            PortLog(PortLogLevel::error, "REDRIVER2-VR", "Cannot open movie %d: %s", arg.render, reason);
            return false;
        }
        credits = arg.credits;
        recapFrames = arg.recap;
        if (credits) {
            char name[128];
            snprintf(name, sizeof(name), "%sDATA/CREDITS.ENG", gDataFolder);
            FS_FixPathSlashes(name);
            InitCredits(name);
        }
        if (subtitles) {
            char name[64];
            snprintf(name, sizeof(name), "FMV\\%d\\RENDER%d.SBN", arg.render / 10, arg.render);
            int count{};
            if (FileExists(name) && LoadfileSeg(name, reinterpret_cast<char*>(&count), 0, 4) == 4 &&
                count > 0 && count <= 128) {
                captions.resize(count);
                const int size = count * sizeof(Caption);
                if (LoadfileSeg(name, reinterpret_cast<char*>(captions.data()), 4, size) != size) captions.clear();
            }
        }
        return true;
    }

    bool decodeVideo() {
        if (!width) {
            width = decoded->width;
            height = decoded->height;
            if (width < 1 || height < 1 || width > 1024 || height > 512) return false;
            color = sws_getContext(width, height, static_cast<AVPixelFormat>(decoded->format),
                                   width, height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        }
        if (!color || width != decoded->width || height != decoded->height) return false;
        // STR headers omit the frame rate; their sector positions preserve A/V timing.
        // AVI packets carry presentation timestamps in the video stream's own units.
        double time;
        if (converted) {
            const auto* stream = file->streams[packet->stream_index];
            const auto timestamp = decoded->best_effort_timestamp;
            if (timestamp == AV_NOPTS_VALUE) return false;
            time = timestamp * av_q2d(stream->time_base);
        } else {
            if (packet->pos < 0) return false;
            time = double(packet->pos) / (rawSector * sectorsPerSecond);
        }
        Picture pic{pictures++, time, {}};
        pic.rgba.resize(size_t(width) * height * 4);
        uint8_t* dest[] = {pic.rgba.data(), nullptr, nullptr, nullptr};
        int strides[] = {width * 4, 0, 0, 0};
        if (sws_scale(color, decoded->data, decoded->linesize, 0, height, dest, strides) != height) return false;
        queued.push_back(std::move(pic));
        return true;
    }

    bool decodeAudio() {
        const int channels = decoded->ch_layout.nb_channels;
        if (channels != 1 && channels != 2) return false;
        if (!speaker) {
            SDL_AudioSpec spec{};
            spec.freq = decoded->sample_rate;
            spec.format = AUDIO_S16SYS;
            spec.channels = channels;
            spec.samples = 512;
            speaker = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
            if (!speaker) return false;
        }
        const float gain = powf(10.f, std::clamp(gMasterVolume, -10000, 0) / 2000.f);
        pcm.clear();
        if (!appendPCM(pcm, decoded, gain)) return false;
        soundSamples += decoded->nb_samples;
        return SDL_QueueAudio(speaker, pcm.data(), pcm.size() * sizeof(int16_t)) == 0;
    }

    bool readPacket() {
        const int status = av_read_frame(file, packet);
        if (status < 0) {
            eof = true;
            return pictures > 0 && (status == AVERROR_EOF || avio_feof(file->pb));
        }
        auto* params = file->streams[packet->stream_index]->codecpar;
        const bool isVideo = params->codec_type == AVMEDIA_TYPE_VIDEO;
        AVCodecContext*& ctx = isVideo ? video : audio;
        if (!ctx) {
            const auto* codec = avcodec_find_decoder(params->codec_id);
            if (!codec || !(ctx = avcodec_alloc_context3(codec)) ||
                avcodec_parameters_to_context(ctx, params) < 0 || avcodec_open2(ctx, codec, nullptr) < 0) return false;
        }
        bool ok = avcodec_send_packet(ctx, packet) >= 0;
        while (ok) {
            const int result = avcodec_receive_frame(ctx, decoded);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) break;
            ok = result >= 0 && (isVideo ? decodeVideo() : decodeAudio());
            av_frame_unref(decoded);
        }
        av_packet_unref(packet);
        return ok;
    }

    void update(bool focused, bool skip) override {
        if (skip) { done = true; return; }
        if (!focused) {
            if (speaker && audioRunning) SDL_PauseAudioDevice(speaker, 1);
            audioRunning = false;
            previous = 0;
            return;
        }
        const Uint64 now = SDL_GetTicks64();
        if (previous) elapsed += (now - previous) / 1000.0;
        previous = now;
        while (!eof && (queued.empty() || queued.back().time < elapsed + .22)) {
            if (!readPacket()) { done = failed = true; return; }
        }
        if (speaker && !audioRunning) {
            SDL_PauseAudioDevice(speaker, 0);
            audioRunning = true;
        }
        while (queued.size() > 1 && queued[1].time <= elapsed) queued.pop_front();
        if (recapFrames && !queued.empty() && queued.front().frame >= recapFrames) done = true;
        if (eof && !queued.empty() && elapsed > queued.back().time + 1.0 / 30 &&
            (!speaker || SDL_GetQueuedAudioSize(speaker) == 0)) done = true;
    }

    void draw(int w, int h) override {
        if (queued.empty()) return;
        const auto& pic = queued.front();
        GLint dest{}, binding{};
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dest);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
        if (!texture) {
            glGenTextures(1, &texture);
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
            glGenFramebuffers(1, &sourceFbo);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, sourceFbo);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        }
        if (displayed != pic.frame + 1) {
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pic.rgba.data());
            displayed = pic.frame + 1;
        }
        const int dw = std::min(w, h * width / height), dh = dw * height / width;
        const int x = (w - dw) / 2, y = (h - dh) / 2;
        bool scissor = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, sourceFbo);
        glBlitFramebuffer(0, height, width, 0, x, y, x + dw, y + dh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, dest);
        glBindTexture(GL_TEXTURE_2D, binding);
        if (scissor) glEnable(GL_SCISSOR_TEST);

        // The startup film plays before the front end allocates an ordering table.
        if (!current || (captions.empty() && !credits)) return;
        ClearCurrentDrawBuffers();
        const int textWidth = credits ? creditsWidth : driveHudWidth;
        const int textHeight = credits ? creditsHeight : driveHudHeight;
        bool text = false;
        for (auto& sub : captions) {
            if (pic.frame < sub.first || pic.frame > sub.last) continue;
            char line[33]{};
            memcpy(line, sub.text, 32);
            char* start = line + strspn(line, " \t");
            if (!*start) continue;
            SetTextColour(128, 128, 128);
            PrintString(start, (textWidth - StringWidth(start)) / 2,
                        std::clamp(int(sub.y) * textHeight / 256, 0, textHeight - 16));
            text = true;
        }
        if (credits) {
            DisplayCredits(pic.frame, [](char* line, int, short y, int brightness) {
                SetTextColour(brightness, brightness, brightness);
                PrintString(line, (creditsWidth - StringWidth(line)) / 2, y * creditsHeight / 256);
            });
        }
        if (text || credits) {
            // Isolate movie text from the display mode of the menu or mission that launched it.
            DISPENV previousDisplay, movieDisplay{};
            DRAWENV previousDraw, movieDraw{};
            GetDispEnv(&previousDisplay);
            GetDrawEnv(&previousDraw);
            SetDefDispEnv(&movieDisplay, 0, 0, textWidth, textHeight);
            SetDefDrawEnv(&movieDraw, 0, 0, textWidth, textHeight);
            movieDraw.dfe = 1;
            PutDispEnv(&movieDisplay);
            DrawOTagEnv((u_long*)(current->ot + 1), &movieDraw);
            PsyX_EndScene();
            PutDispEnv(&previousDisplay);
            PutDrawEnv(&previousDraw);
        }
    }
};
}

void SetSecondStoryDisc(const char* path) {
    secondDisc = path ? path : "";
}

bool QuestSelectStoryDisc(int disc) {
    static const std::string firstImage = g_cdImageBinaryFileName;
    const int marker = disc == 0 ? 1 : 16;
    if (!g_cdImageBinaryFileName[0]) return !movieSource(marker).empty();
    long long begin;
    int sectors;
    if (movieExtent(marker, begin, sectors)) return true;
    static const auto siblingImage = (std::filesystem::path(firstImage).parent_path() / "Driver2CD2.bin").string();
    const char* path = disc == 0 ? firstImage.c_str() : (secondDisc.empty() ? siblingImage.c_str() : secondDisc.c_str());
    if (!*path || strcmp(path, g_cdImageBinaryFileName) == 0) return false;
    FILE* probe = fopen(path, "rb");
    if (!probe) return false;
    fclose(probe);
    const std::string previous = g_cdImageBinaryFileName;
    PsyX_CDFS_Init(path, 0, 0);
    if (CdInit() && movieExtent(marker, begin, sectors)) {
        ResetCityType();
        return true;
    }
    PsyX_CDFS_Init(previous.c_str(), 0, 0);
    CdInit();
    return false;
}

const char* QuestPrepareStory() {
    if (!QuestSelectStoryDisc(0) || movieSource(2).empty()) return "Opening movies require Driver 2 disc 1";
    return QuestPrepareRide(0, false);
}

bool QuestPlayMovies(const RENDER_ARGS& args) {
    const bool audioReady = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    bool ok = audioReady, running = true;
    for (int i = 0; ok && i < args.nRenders; ++i) {
        if (dataOnlyTrack() && movieSource(args.Args[i].render).rfind("subfile,", 0) == 0) continue;
        DiscMovie movie;
        ok = movie.open(args.Args[i], args.subtitle);
        while (ok && !movie.done && running) running = PresentGameFrame(false, &movie);
        ok = ok && !movie.failed && running;
        PortLog(ok ? PortLogLevel::info : PortLogLevel::error, "REDRIVER2-VR",
                            "Movie %d %s at frame %d, %d audio samples", args.Args[i].render,
                            ok ? "finished" : "failed", movie.displayed, movie.soundSamples);
    }
    if (audioReady) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (!running) SetState(STATE_NONE);
    else if (!ok) {
        QuestStoryError("Movie unavailable on the installed disc");
        SetState(STATE_INITFRONTEND, (void*)1);
    }
    return ok;
}

// Voice banks interleave up to eight ADPCM tracks. Each channel has its own EOF sector.
static unsigned int decodeVoice(FILE* fp, long long begin, int sectors, int track) {
    const auto* codec = avcodec_find_decoder(AV_CODEC_ID_ADPCM_XA);
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    bool ok = codec && ctx && pkt && frame && av_new_packet(pkt, 2304) == 0 && fseeko(fp, begin, SEEK_SET) == 0;
    std::vector<int16_t> pcm;
    unsigned char sector[rawSector];
    for (int i = 0; ok && i < sectors; ++i) {
        if (fread(sector, 1, rawSector, fp) != rawSector) { ok = false; break; }
        if (!(sector[18] & 4) || (track>=0 && sector[17]!=track)) continue;
        if (!avcodec_is_open(ctx)) {
            av_channel_layout_default(&ctx->ch_layout, (sector[19] & 1) + 1);
            ctx->sample_rate = (sector[19] & 4) ? 18900 : 37800;
            ctx->block_align = 128;
            if (avcodec_open2(ctx, codec, nullptr) < 0) { ok = false; break; }
        }
        memcpy(pkt->data, sector + 24, 2304);
        ok = avcodec_send_packet(ctx, pkt) >= 0 && avcodec_receive_frame(ctx, frame) >= 0 && appendPCM(pcm, frame, 1.f);
        av_frame_unref(frame);
        if (sector[18] & 0x80) break;
    }
    ALuint buffer{};
    if (ok && !pcm.empty()) {
        alGetError();
        alGenBuffers(1, &buffer);
        alBufferData(buffer, ctx->ch_layout.nb_channels == 2 ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16,
                     pcm.data(), pcm.size() * sizeof(int16_t), ctx->sample_rate);
        if (alGetError() != AL_NO_ERROR) { alDeleteBuffers(1, &buffer); buffer = 0; }
    }
    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&ctx);
    fclose(fp);
    return buffer;
}

unsigned int QuestLoadDiscVoice(int bank, int track) {
    if (dataOnlyTrack()) return 0;
    if (bank < 0 || bank > 3 || track < 0 || track > 7) return 0;
    char path[96];
    snprintf(path, sizeof(path), "\\%sXA\\XABNK0%d.XA;1", gDataFolder, bank + 1);
    long long begin;
    int sectors;
    if (!discExtent(path, begin, sectors)) return 0;
    FILE* fp = fopen(g_cdImageBinaryFileName, "rb");
    if (!fp) return 0;
    return decodeVoice(fp,begin,sectors,track);
}

void QuestPlayPhoneMessage(int message) {
    static ALuint source, buffer;
    if (source) { alSourceStop(source); alDeleteSources(1,&source); source=0; }
    if (buffer) { alDeleteBuffers(1,&buffer); buffer=0; }
    if (message<1) return;
    char path[256];
    snprintf(path,sizeof(path),"%sD1PACK1/PHONE/ANS%d.XA",gDataFolder,message);
    FS_FixPathSlashes(path);
    FILE* fp=fopen(path,"rb");
    if (!fp) return;
    if (fseeko(fp,0,SEEK_END)!=0) { fclose(fp); return; }
    const auto size=ftello(fp);
    if (size<=0 || size>32*1024*1024 || size%rawSector) { fclose(fp); return; }
    buffer=decodeVoice(fp,0,int(size/rawSector),-1);
    if (buffer) {
        alGenSources(1,&source);
        alSourcei(source,AL_SOURCE_RELATIVE,AL_TRUE);
        alSourcei(source,AL_BUFFER,buffer);
        alSourcef(source,AL_GAIN,std::clamp((10000+gMasterVolume)/10000.f,0.f,1.f));
        alSourcePlay(source);
    }
}
