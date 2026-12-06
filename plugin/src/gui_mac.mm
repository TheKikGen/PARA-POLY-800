// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800 (GUI host from PRO8)
// plugin/src/gui.h for macOS: the panel in a WKWebView
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#include "gui.h"

// Distinct Obj-C class names per plugin variant and version so PARA-POLY-800 and PARA-POLY-800EX never collide in the same DAW process.
#ifndef PARA_VERSION_ID
#define PARA_VERSION_ID 0_0_5
#endif
#define PP_CAT2(a, b) a##_##b
#define PP_CAT(a, b) PP_CAT2(a, b)
#if PARA_PURE
#define PP_WEBVIEW_CLASS PP_CAT(PP800PureWebView, PARA_VERSION_ID)
#define PP_BRIDGE_CLASS PP_CAT(PP800PureBridge, PARA_VERSION_ID)
#else
#define PP_WEBVIEW_CLASS PP_CAT(PP800ExWebView, PARA_VERSION_ID)
#define PP_BRIDGE_CLASS PP_CAT(PP800ExBridge, PARA_VERSION_ID)
#endif

static inline bool is_panel_arrow_key(NSEvent* e) {
    const unsigned short kc = e.keyCode;
    return kc >= 123 && kc <= 126;   // Left / Right / Down / Up arrows used for panel parameter navigation
}

// the web view hands key presses to the host (Logic's Musical Typing, transport keys, ...) unless the user is typing
// into a text field of the panel (preset name, search) or using arrow keys to step parameters
@interface PP_WEBVIEW_CLASS : WKWebView { @public bool textFocus; } @end
@implementation PP_WEBVIEW_CLASS
- (void)keyDown:(NSEvent*)e { if (textFocus || is_panel_arrow_key(e)) [super keyDown:e]; else [self.nextResponder keyDown:e]; }
- (void)keyUp:(NSEvent*)e { if (textFocus || is_panel_arrow_key(e)) [super keyUp:e]; else [self.nextResponder keyUp:e]; }
- (void)flagsChanged:(NSEvent*)e { if (textFocus) [super flagsChanged:e]; else [self.nextResponder flagsChanged:e]; }
- (BOOL)performKeyEquivalent:(NSEvent*)e { return textFocus ? [super performKeyEquivalent:e] : NO; }
@end
@interface PP_BRIDGE_CLASS : NSObject <WKScriptMessageHandler> { @public para::Core* core; PP_WEBVIEW_CLASS* __weak view; } @end
@implementation PP_BRIDGE_CLASS
- (void)userContentController:(WKUserContentController*)uc didReceiveScriptMessage:(WKScriptMessage*)msg {
    (void)uc;
    NSDictionary* m = msg.body; if (![m isKindOfClass:[NSDictionary class]]) return;
    id tVal = m[@"t"];
    if ([tVal isKindOfClass:[NSString class]] && [tVal isEqualToString:@"textfocus"]) {
        PP_WEBVIEW_CLASS* v = view;
        if (v) v->textFocus = [m[@"on"] respondsToSelector:@selector(intValue)] && [m[@"on"] intValue] != 0;
        return;
    }
    if (![NSJSONSerialization isValidJSONObject:m]) return;
    NSData* j = [NSJSONSerialization dataWithJSONObject:m options:0 error:nil];
    if (core && j) {
        try {
            core->handle_json(std::string((const char*)j.bytes, j.length));
        } catch (...) {}
    }
}
@end

namespace paragui {

struct View { para::Core* core; PP_WEBVIEW_CLASS* web; PP_BRIDGE_CLASS* bridge; };

const char* window_api() { return CLAP_WINDOW_API_COCOA; }

View* create(para::Core* core, const std::string& resources, uint32_t w, uint32_t h) {
    if (!core) return nullptr;
    View* v = nullptr;
    try {
        v = new View{core, nil, nil};
        WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
        v->bridge = [PP_BRIDGE_CLASS new];
        if (!cfg || !v->bridge) { delete v; return nullptr; }
        v->bridge->core = core;
        [cfg.userContentController addScriptMessageHandler:v->bridge name:@"ab"];
        v->web = [[PP_WEBVIEW_CLASS alloc] initWithFrame:NSMakeRect(0, 0, w, h) configuration:cfg];
        if (!v->web) {
            [cfg.userContentController removeScriptMessageHandlerForName:@"ab"];
            v->bridge->core = nullptr;
            delete v;
            return nullptr;
        }
        v->bridge->view = v->web;
        v->web.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        // drawsBackground is not public WKWebView API; if a future macOS drops the key, keep the opaque view
        // instead of failing the whole editor.
        @try { [v->web setValue:@NO forKey:@"drawsBackground"]; } @catch (NSException*) {}
        __weak PP_WEBVIEW_CLASS* weak = v->web;
        core->set_js([weak](const std::string& s) {
            NSString* js = [NSString stringWithUTF8String:s.c_str()];
            if (!js && !s.empty()) js = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSISOLatin1StringEncoding];
            if (!js) return;
            dispatch_async(dispatch_get_main_queue(), ^{ WKWebView* wv = weak; if (wv) [wv evaluateJavaScript:js completionHandler:nil]; });
        });
        if (!resources.empty()) {
            NSString* dir = [NSString stringWithUTF8String:resources.c_str()];
            if (dir && dir.length > 0) {
                NSURL* u = [NSURL fileURLWithPath:[dir stringByAppendingPathComponent:@"ui.html"]];
                [v->web loadFileURL:u allowingReadAccessToURL:[u URLByDeletingLastPathComponent]];
            }
        }
        return v;
    } catch (...) {
        destroy(v);
        return nullptr;
    }
}
void destroy(View* v) {
    if (!v) return;
    if (v->core) v->core->set_js(nullptr);
    if (v->bridge) { v->bridge->core = nullptr; v->bridge->view = nil; }
    [v->web.configuration.userContentController removeScriptMessageHandlerForName:@"ab"];
    [v->web removeFromSuperview]; v->web = nil; v->bridge = nil;
    delete v;
}
bool set_parent(View* v, const clap_window_t* win) {
    if (!win || (win->api && strcmp(win->api, CLAP_WINDOW_API_COCOA))) return false;
    NSView* parent = (__bridge NSView*)win->cocoa; if (!parent || !v || !v->web) return false;
    NSRect f = v->web.frame; [v->web setFrame:NSMakeRect(0, 0, f.size.width, f.size.height)]; [parent addSubview:v->web]; return true;
}
void set_size(View* v, uint32_t w, uint32_t h) { if (v && v->web) [v->web setFrameSize:NSMakeSize(w, h)]; }
void set_visible(View* v, bool on) { if (v && v->web) [v->web setHidden:!on]; }
void deinit() {}

}  // namespace paragui
