/*
 * libmedia_shim: audio interface signatures of Android 4.0 that the NVIDIA OMX
 * core (libnvomx.so) is linked against. Android 7 has the same functions with
 * other signatures; the calls are forwarded. The legacy AudioTrack
 * constructor (channel count instead of a mask) no longer exists and its
 * object has another layout, so it only reports an error.
 */

#include <log/log.h>

// Android 7
extern "C" int _ZN7android11AudioSystem9getOutputE19audio_stream_type_tj14audio_format_tj20audio_output_flags_tPK20audio_offload_info_t(
        int stream, unsigned samplingRate, int format, unsigned channelMask, unsigned flags, const void* offloadInfo);
extern "C" int _ZN7android11AudioSystem19getOutputFrameCountEPj19audio_stream_type_t(unsigned* frameCount, int stream);
extern "C" int _ZN7android11AudioSystem21getOutputSamplingRateEPj19audio_stream_type_t(unsigned* samplingRate, int stream);
extern "C" int _ZN7android10AudioTrack5writeEPKvjb(void* self, const void* buffer, unsigned size, bool blocking);

// Android 4.0: getOutput(stream, samplingRate, channelMask, format, flags)
extern "C" int _ZN7android11AudioSystem9getOutputE19audio_stream_type_tjjj27audio_policy_output_flags_t(
        int stream, unsigned samplingRate, unsigned channelMask, unsigned format, unsigned flags) {
    return _ZN7android11AudioSystem9getOutputE19audio_stream_type_tj14audio_format_tj20audio_output_flags_tPK20audio_offload_info_t(
            stream, samplingRate, format, channelMask, flags, 0);
}

// Android 4.0: getOutputFrameCount(int* frameCount, int stream)
extern "C" int _ZN7android11AudioSystem19getOutputFrameCountEPii(int* frameCount, int stream) {
    return _ZN7android11AudioSystem19getOutputFrameCountEPj19audio_stream_type_t((unsigned*) frameCount, stream);
}

// Android 4.0: getOutputSamplingRate(int* samplingRate, int stream)
extern "C" int _ZN7android11AudioSystem21getOutputSamplingRateEPii(int* samplingRate, int stream) {
    return _ZN7android11AudioSystem21getOutputSamplingRateEPj19audio_stream_type_t((unsigned*) samplingRate, stream);
}

// Android 4.0: AudioTrack(streamType, sampleRate, format, channelCount, frameCount, flags, cbf,
// user, notificationFrames, sessionId)
extern "C" void _ZN7android10AudioTrackC1EijiiijPFviPvS1_ES1_ii(
        void* self, int streamType, unsigned samplingRate, int format, int channelCount, int frameCount,
        unsigned flags, void* cbf, void* user, int notificationFrames, int sessionId) {
    (void) self; (void) streamType; (void) samplingRate; (void) format; (void) channelCount; (void) frameCount;
    (void) flags; (void) cbf; (void) user; (void) notificationFrames; (void) sessionId;
    ALOGE("libmedia_shim: the legacy android::AudioTrack constructor is not available on this release");
}

// Android 4.0: AudioTrack::write(const void*, size_t), a blocking write
extern "C" int _ZN7android10AudioTrack5writeEPKvj(void* self, const void* buffer, unsigned size) {
    return _ZN7android10AudioTrack5writeEPKvjb(self, buffer, size, true);
}

// Android 4.0: AudioTrack::latency() const and initCheck() const. On Android 7 both are
// inline members of an object of another layout; there is nothing to forward to.
// initCheck reports an error so that a caller sees an unusable track.
extern "C" unsigned _ZNK7android10AudioTrack7latencyEv(const void* self) {
    (void) self;
    return 0;
}

extern "C" int _ZNK7android10AudioTrack9initCheckEv(const void* self) {
    (void) self;
    return -19;  // NO_INIT
}
