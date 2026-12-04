// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// core/platform.h for macOS
#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <AudioToolbox/AudioToolbox.h>
#include "platform.h"
#include "p8_import.h"

namespace para::platform {

std::string user_dir(const std::string& app) {
    NSString* base = [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES) firstObject];
    NSString* leaf = [NSString stringWithUTF8String:app.c_str()];
    if (!base || !leaf) return "";
    NSString* d = [base stringByAppendingPathComponent:leaf];
    if (!d) return "";
    [[NSFileManager defaultManager] createDirectoryAtPath:d withIntermediateDirectories:YES attributes:nil error:nil];
    return d.UTF8String ?: "";
}
std::string pick_open(const std::vector<std::string>& exts) {
    NSOpenPanel* o = [NSOpenPanel openPanel]; NSMutableArray<UTType*>* a = [NSMutableArray array];
    for (auto& e : exts) { UTType* t = [UTType typeWithFilenameExtension:[NSString stringWithUTF8String:e.c_str()]]; if (t) [a addObject:t]; }
    o.allowedContentTypes = a; o.allowsMultipleSelection = NO;
    return [o runModal] == NSModalResponseOK ? (o.URL.path.UTF8String ?: "") : "";
}
bool read_audio(const std::string& path, std::vector<float>& out, double& sr) {
    out.clear();
    NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
    if (!nsPath) return false;
    ExtAudioFileRef f; NSURL* u = [NSURL fileURLWithPath:nsPath];
    if (!u || ExtAudioFileOpenURL((__bridge CFURLRef)u, &f) != noErr) return false;
    AudioStreamBasicDescription in{};
    UInt32 sz = sizeof in;
    if (ExtAudioFileGetProperty(f, kExtAudioFileProperty_FileDataFormat, &sz, &in) != noErr ||
        !p8imp::valid_tape_rate(in.mSampleRate) || !in.mChannelsPerFrame || in.mChannelsPerFrame > 64) {
        ExtAudioFileDispose(f);
        return false;
    }
    sr = in.mSampleRate;
    const UInt32 channels = in.mChannelsPerFrame;
    constexpr UInt32 Block = 4096;
    const UInt32 bytesPerFrame = (UInt32)sizeof(float) * channels;
    AudioStreamBasicDescription fm{sr, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
                                   bytesPerFrame, 1, bytesPerFrame, channels, 32, 0};
    if (ExtAudioFileSetProperty(f, kExtAudioFileProperty_ClientDataFormat, sizeof fm, &fm) != noErr) {
        ExtAudioFileDispose(f);
        return false;
    }
    std::vector<float> buf(Block * channels);
    bool ok = true;
    for (;;) {
        AudioBufferList bl{1, {{channels, Block * bytesPerFrame, buf.data()}}};
        UInt32 frames = Block;
        if (ExtAudioFileRead(f, &frames, &bl) != noErr || frames > p8imp::MaxTapeSamples - out.size()) {
            ok = false;
            break;
        }
        if (!frames) break;
        for (UInt32 i = 0; i < frames; ++i) out.push_back(buf[i * channels]);
    }
    ExtAudioFileDispose(f);
    return ok && !out.empty();
}

static NSUserDefaults* prefs() { static NSUserDefaults* u = [[NSUserDefaults alloc] initWithSuiteName:@"com.mtzvfilm.parapoly800"]; return u; }
bool pref_get(const char* key, double& v) {
    if (!key) return false;
    NSString* k = [NSString stringWithUTF8String:key]; if (!k || ![prefs() objectForKey:k]) return false;
    v = [prefs() doubleForKey:k]; return true;
}
void pref_set(const char* key, double v) {
    if (!key) return;
    NSString* k = [NSString stringWithUTF8String:key];
    if (k) [prefs() setDouble:v forKey:k];
}

}  // namespace para::platform
