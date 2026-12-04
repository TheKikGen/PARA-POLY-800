// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800 (GUI host from PRO8)
// plugin/src/gui.h for Windows: the panel (embedded ui/panel.html) in a WebView2 control inside a child window of the host.
// Needs the WebView2 Runtime (part of Windows 10/11 with Edge) and the WebView2 SDK (fetched by plugin/CMakeLists.txt).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <wrl.h>
#include <WebView2.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include "gui.h"
#include "para_embedded.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace paragui {

static const UINT WM_P8_JS = WM_APP + 0x38;
static const UINT WM_P8_MSG = WM_APP + 0x39;   // a panel message, handled outside the WebView2 event (file dialogs are modal)
#if PARA_PURE
static const wchar_t* CLASS_NAME = L"PARAPOLY800PurePanelWindow";
#else
static const wchar_t* CLASS_NAME = L"PARAPOLY800ExPanelWindow";
#endif
static bool classRegistered = false;

static std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
static std::string utf8(const wchar_t* w) {
    if (!w || !*w) return "";
    int len = (int)wcslen(w), n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr); return s;
}

// JavaScript calls from any thread go through this bounded queue
// and are run on the UI thread when the window gets WM_P8_JS.
static constexpr size_t MaxJsQueueSize = 256;
static constexpr size_t MaxInboxSize = 256;
struct JsQueue { std::mutex m; std::vector<std::string> q; HWND hwnd = nullptr; bool posted = false; };

struct View {
    para::Core* core = nullptr;
    std::shared_ptr<JsQueue> jq;
    HWND hwnd = nullptr;
    ComPtr<ICoreWebView2Controller> ctl;
    ComPtr<ICoreWebView2> wv;
    uint32_t w = 1280, h = 784;
    bool visible = true;
    bool inboxPosted = false;
    std::vector<std::string> inbox;             // bounded panel messages (UI thread only)
    std::shared_ptr<std::atomic<bool>> alive;   // async WebView2 callbacks check it after destroy()
};

const char* window_api() { return CLAP_WINDOW_API_WIN32; }

static HINSTANCE module_instance() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(reinterpret_cast<void*>(&module_instance)), &m);
    return (HINSTANCE)m;
}

static void run_js(View* v) {
    try {
        const auto alive = v->alive;
        std::vector<std::string> q;
        {
            std::lock_guard<std::mutex> l(v->jq->m);
            v->jq->posted = false;
            q.swap(v->jq->q);
        }
        auto wv = v->wv;
        if (!wv) return;   // the panel is not loaded yet: it asks for the whole state ('ready') once it is
        for (auto& s : q) {
            if (!alive->load(std::memory_order_acquire)) break;
            const std::wstring ws = wide(s);
            if (!ws.empty() || s.empty()) wv->ExecuteScript(ws.c_str(), nullptr);
        }
    } catch (...) {}
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    View* v = (View*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_P8_JS: if (v) run_js(v); return 0;
    case WM_P8_MSG:
        if (v) {
            try {
                const auto alive = v->alive;
                para::Core* core = v->core;
                v->inboxPosted = false;
                std::vector<std::string> q;
                q.swap(v->inbox);
                for (auto& m : q) {
                    if (!alive->load(std::memory_order_acquire) || !core) break;
                    try { core->handle_json(m); } catch (...) {}
                }
            } catch (...) {}
        }
        return 0;
    case WM_SIZE:
        if (v && v->ctl) { RECT r; GetClientRect(hwnd, &r); v->ctl->put_Bounds(r); }
        return 0;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static bool register_class() {
    if (classRegistered) return true;
    WNDCLASSEXW wc = {}; wc.cbSize = sizeof wc; wc.lpfnWndProc = wndproc; wc.hInstance = module_instance();
    wc.lpszClassName = CLASS_NAME; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    classRegistered = RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    return classRegistered;
}

static std::wstring user_data_dir() {   // WebView2 needs a writable profile folder: %LOCALAPPDATA%\PARA-POLY-800\WebView2 (not next to the DAW's .exe)
    PWSTR p = nullptr; std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p && *p) d = std::wstring(p) + L"\\PARA-POLY-800\\WebView2";
    CoTaskMemFree(p); return d;
}

// ui.html calls window.webkit.messageHandlers.p8.postMessage(obj) (the WKWebView API): forward it to WebView2
static const wchar_t* BRIDGE_JS =
    L"window.webkit = { messageHandlers: { ab: { postMessage: function (m) { window.chrome.webview.postMessage(m); } } } };";

static void start_webview(View* v) {
    auto alive = v->alive;
    std::wstring udd = user_data_dir();
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, udd.empty() ? nullptr : udd.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([v, alive](HRESULT r, ICoreWebView2Environment* env) -> HRESULT {
            if (!*alive || FAILED(r) || !env) return S_OK;
            return env->CreateCoreWebView2Controller(v->hwnd,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([v, alive](HRESULT r2, ICoreWebView2Controller* ctl) -> HRESULT {
                    if (!*alive || FAILED(r2) || !ctl) return S_OK;
                    v->ctl = ctl;
                    if (FAILED(v->ctl->get_CoreWebView2(&v->wv)) || !v->wv) return S_OK;
                    ComPtr<ICoreWebView2Settings> s;
                    if (SUCCEEDED(v->wv->get_Settings(&s))) {
                        s->put_AreDefaultContextMenusEnabled(FALSE); s->put_IsStatusBarEnabled(FALSE); s->put_IsZoomControlEnabled(FALSE);
#ifdef NDEBUG
                        s->put_AreDevToolsEnabled(FALSE);
#endif
                    }
                    EventRegistrationToken tok;
                    v->wv->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                        [v, alive](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                            try {
                                if (!*alive || !a) return S_OK;
                                LPWSTR j = nullptr;
                                if (SUCCEEDED(a->get_WebMessageAsJson(&j)) && j) {
                                    std::string msg = utf8(j);
                                    CoTaskMemFree(j);
                                    if (v->inbox.size() >= MaxInboxSize) v->inbox.erase(v->inbox.begin());
                                    v->inbox.push_back(std::move(msg));
                                    if (!v->inboxPosted && v->hwnd && PostMessageW(v->hwnd, WM_P8_MSG, 0, 0))
                                        v->inboxPosted = true;   // no modal dialog inside the WebView2 event
                                }
                            } catch (...) {}
                            return S_OK;
                        }).Get(), &tok);
                    RECT rc; GetClientRect(v->hwnd, &rc); v->ctl->put_Bounds(rc); v->ctl->put_IsVisible(v->visible ? TRUE : FALSE);
                    // navigate once the bridge script is registered (the add call completes asynchronously)
                    HRESULT hrBridge = v->wv->AddScriptToExecuteOnDocumentCreated(BRIDGE_JS,
                        Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([v, alive](HRESULT, LPCWSTR) -> HRESULT {
                            if (*alive && v->wv) v->wv->NavigateToString(wide(para_embedded_ui_html()).c_str());
                            return S_OK;
                        }).Get());
                    if (FAILED(hrBridge) && *alive && v->wv) v->wv->NavigateToString(wide(para_embedded_ui_html()).c_str());
                    return S_OK;
                }).Get());
        }).Get());
    if (FAILED(hr))
        MessageBoxW(v->hwnd, L"PARA/POLY-800 needs the Microsoft Edge WebView2 Runtime for its panel.\nhttps://developer.microsoft.com/microsoft-edge/webview2/",
                    L"PARA/POLY-800", MB_OK | MB_ICONWARNING);
}

View* create(para::Core* core, const std::string&, uint32_t w, uint32_t h) {
    if (!core) return nullptr;
    View* v = nullptr;
    try {
        v = new View();
        v->core = core; v->w = w; v->h = h;
        v->jq = std::make_shared<JsQueue>();
        v->alive = std::make_shared<std::atomic<bool>>(true);
        auto jq = v->jq;
        core->js = [jq](const std::string& s) {
            try {
                std::lock_guard<std::mutex> l(jq->m);
                if (!jq->hwnd) return;
                if (s.rfind("hostParams(", 0) == 0 && !jq->q.empty() && jq->q.back().rfind("hostParams(", 0) == 0) {
                    jq->q.back() = s;
                } else {
                    if (jq->q.size() >= MaxJsQueueSize) {
                        auto it = std::find_if(jq->q.begin(), jq->q.end(), [](const std::string& entry) {
                            return entry.rfind("hostParams(", 0) == 0;
                        });
                        jq->q.erase(it != jq->q.end() ? it : jq->q.begin());
                    }
                    jq->q.push_back(s);
                }
                if (!jq->posted && PostMessageW(jq->hwnd, WM_P8_JS, 0, 0)) jq->posted = true;
            } catch (...) {}
        };
        return v;
    } catch (...) {
        delete v;
        return nullptr;
    }
}
bool set_parent(View* v, const clap_window_t* win) {
    if (!v || !win || (win->api && strcmp(win->api, CLAP_WINDOW_API_WIN32)) || !win->win32 || !register_class()) return false;
    try {
        if (v->hwnd) {
            SetParent(v->hwnd, (HWND)win->win32);
            SetWindowPos(v->hwnd, nullptr, 0, 0, (int)v->w, (int)v->h, SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
            if (v->ctl) v->ctl->NotifyParentWindowPositionChanged();
            return true;
        }
        const DWORD style = WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | (v->visible ? WS_VISIBLE : 0);
        v->hwnd = CreateWindowExW(0, CLASS_NAME, L"PARA/POLY-800", style,
                                  0, 0, (int)v->w, (int)v->h, (HWND)win->win32, nullptr, module_instance(), nullptr);
        if (!v->hwnd) return false;
        SetWindowLongPtrW(v->hwnd, GWLP_USERDATA, (LONG_PTR)v);
        { std::lock_guard<std::mutex> l(v->jq->m); v->jq->hwnd = v->hwnd; v->jq->posted = false; }
        start_webview(v);
        return true;
    } catch (...) {
        return false;
    }
}
void set_size(View* v, uint32_t w, uint32_t h) {
    if (!v) return; v->w = w; v->h = h;
    if (v->hwnd) SetWindowPos(v->hwnd, nullptr, 0, 0, (int)w, (int)h, SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
}
void set_visible(View* v, bool on) {
    if (!v) return; v->visible = on;
    if (v->hwnd) ShowWindow(v->hwnd, on ? SW_SHOW : SW_HIDE);
    if (v->ctl) v->ctl->put_IsVisible(on ? TRUE : FALSE);
}
void destroy(View* v) {
    if (!v) return;
    *v->alive = false;
    if (v->core) v->core->js = nullptr;
    {
        std::lock_guard<std::mutex> l(v->jq->m);
        v->jq->hwnd = nullptr;
        v->jq->posted = false;
        v->jq->q.clear();
    }
    v->inbox.clear();
    v->inboxPosted = false;
    if (v->ctl) v->ctl->Close();
    v->wv.Reset(); v->ctl.Reset();
    if (v->hwnd) { SetWindowLongPtrW(v->hwnd, GWLP_USERDATA, 0); DestroyWindow(v->hwnd); }
    delete v;   // pending WebView2 callbacks hold their own copy of `alive` and check it before touching the View
}
void deinit() {
    if (classRegistered) {
        UnregisterClassW(CLASS_NAME, module_instance());
        classRegistered = false;
    }
}

}  // namespace paragui
