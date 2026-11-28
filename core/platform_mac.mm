// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// core/platform.h for macOS
#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <AudioToolbox/AudioToolbox.h>
#include "platform.h"

namespace para::platform {

std::string user_dir(const std::string& app) {
    NSString* d = [[NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES) firstObject]
        stringByAppendingPathComponent:[NSString stringWithUTF8String:app.c_str()]];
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
    ExtAudioFileRef f; NSURL* u = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
    if (ExtAudioFileOpenURL((__bridge CFURLRef)u, &f) != noErr) return false;
    AudioStreamBasicDescription in{}; UInt32 sz = sizeof(in); ExtAudioFileGetProperty(f, kExtAudioFileProperty_FileDataFormat, &sz, &in); sr = in.mSampleRate;
    const int nch = std::max(1, (int)in.mChannelsPerFrame);
    AudioStreamBasicDescription fm{sr, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked, (UInt32)(4 * nch), 1, (UInt32)(4 * nch), (UInt32)nch, 32, 0};
    ExtAudioFileSetProperty(f, kExtAudioFileProperty_ClientDataFormat, sizeof(fm), &fm);
    std::vector<float> buf(65536 * nch);
    for (;;) { AudioBufferList bl; bl.mNumberBuffers = 1; bl.mBuffers[0].mNumberChannels = nch; bl.mBuffers[0].mDataByteSize = (UInt32)(buf.size() * 4); bl.mBuffers[0].mData = buf.data();
        UInt32 fr = 65536; if (ExtAudioFileRead(f, &fr, &bl) != noErr || fr == 0) break; for (UInt32 i = 0; i < fr; i++) out.push_back(buf[i * nch]); }
    ExtAudioFileDispose(f); return !out.empty();
}
static NSUserDefaults* prefs() { static NSUserDefaults* u = [[NSUserDefaults alloc] initWithSuiteName:@"com.mtzvfilm.parapoly800"]; return u; }
bool pref_get(const char* key, double& v) {
    NSString* k = [NSString stringWithUTF8String:key]; if (![prefs() objectForKey:k]) return false;
    v = [prefs() doubleForKey:k]; return true;
}
void pref_set(const char* key, double v) { [prefs() setDouble:v forKey:[NSString stringWithUTF8String:key]]; }

}  // namespace para::platform
