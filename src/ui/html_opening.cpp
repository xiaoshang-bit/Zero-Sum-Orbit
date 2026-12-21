#include "html_opening.hpp"

#ifdef _WIN32
#include <windows.h>
#include <wrl.h>
#include <webview2/WebView2.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>

namespace moonflight {
namespace {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

// The page owns every draw and its own clock. Observe its existing single-play
// stop signal and intercept the page's playback controls for the game only.
// Queue the observer in the same script task as play(0), so Chromium cannot
// paint an initial frame between the two requestAnimationFrame registrations.
constexpr wchar_t kBridge[] = LR"JS(
(() => {
  const send = message => window.chrome.webview.postMessage(message);
  const skip = event => {
    event.preventDefault();
    event.stopImmediatePropagation();
    send('skip');
  };
  window.addEventListener('pointerdown', e => { if (e.button === 0) skip(e); }, true);
  window.addEventListener('click', e => e.stopImmediatePropagation(), true);
  window.addEventListener('keydown', e => {
    if (e.code === 'Escape' || e.code === 'Space') skip(e);
    else e.stopImmediatePropagation();
  }, true);
  let start = null, last = -1;
  window.__openingElapsed = 0;
  document.addEventListener('visibilitychange', () => { start = null; });
  function observe(now) {
    if (start === null) start = now - window.__openingElapsed * 1000;
    const seconds = window.__openingElapsed = Math.min(8, (now - start) * .001);
    if (document.body.classList.contains('still')) {
      requestAnimationFrame(() => send('finished'));
      return;
    }
    if (seconds - last >= .25) {
      send(String(Math.round(seconds * 1000)));
      last = seconds;
    }
    requestAnimationFrame(observe);
  }
  requestAnimationFrame(observe);
})();
)JS";

class WindowOpening final : public HtmlOpening, public std::enable_shared_from_this<WindowOpening> {
    HWND window;
    RECT bounds{};
    ComPtr<ICoreWebView2Controller> controller;
    State state = State::Starting;
    HRESULT error = S_OK;
    bool initialized = false;
    double last_seconds = 0.;
    Clock::time_point last_message = Clock::now();
    std::wstring document;

    void fail(HRESULT result) {
        error = FAILED(result) ? result : E_FAIL;
        state = State::Failed;
    }

    void resize() {
        RECT area{};
        if (GetClientRect(window, &area) && !IsRectEmpty(&area) && !EqualRect(&area, &bounds)) {
            const auto hr = controller->put_Bounds(area);
            if (FAILED(hr)) fail(hr);
            else bounds = area;
        }
    }

    void receive(const wchar_t* message) {
        if (state != State::Starting && state != State::Playing) return;
        if (std::wcscmp(message, L"skip") == 0) {
            last_seconds = seconds();
            state = State::Skipped;
        } else if (std::wcscmp(message, L"finished") == 0) {
            last_seconds = 8.;
            state = State::Finished;
        } else {
            wchar_t* end = nullptr;
            const auto ms = std::wcstol(message, &end, 10);
            if (message == end || *end || ms < 0 || ms > 8000) return;
            last_seconds = ms * .001;
            last_message = Clock::now();
            state = State::Playing;
        }
    }

    HRESULT navigate(ICoreWebView2Controller* view) {
        controller = view;
        ComPtr<ICoreWebView2Controller2> color;
        if (SUCCEEDED(controller.As(&color))) color->put_DefaultBackgroundColor({255,0,0,0});
        resize();
        if (state == State::Failed) return error;
        ComPtr<ICoreWebView2> page;
        HRESULT hr = view->get_CoreWebView2(&page);
        if (FAILED(hr)) return hr;
        ComPtr<ICoreWebView2Settings> settings;
        if (SUCCEEDED(page->get_Settings(&settings))) {
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_AreDefaultScriptDialogsEnabled(FALSE);
            ComPtr<ICoreWebView2Settings3> keyboard;
            if (SUCCEEDED(settings.As(&keyboard))) keyboard->put_AreBrowserAcceleratorKeysEnabled(FALSE);
        }
        EventRegistrationToken token{};
        hr = page->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [owner = weak_from_this()](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                auto self = owner.lock();
                if (!self) return S_OK;
                LPWSTR message = nullptr;
                if (SUCCEEDED(args->TryGetWebMessageAsString(&message)) && message) {
                    self->receive(message);
                    CoTaskMemFree(message);
                }
                return S_OK;
            }).Get(), &token);
        if (FAILED(hr)) return hr;
        hr = page->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
            [owner = weak_from_this()](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
                if (auto self = owner.lock()) self->fail(E_FAIL);
                return S_OK;
            }).Get(), &token);
        if (FAILED(hr)) return hr;
        hr = view->put_IsVisible(TRUE);
        if (FAILED(hr)) return hr;
        return page->NavigateToString(document.c_str());
    }

public:
    explicit WindowOpening(HWND parent) : window(parent) {}

    void start(const std::wstring& html, const std::wstring& profile) {
        const auto tail = html.rfind(L"</script>");
        if (!IsWindow(window) || tail == std::wstring::npos || profile.empty()) {
            fail(E_INVALIDARG);
            return;
        }
        document = html;
        document.insert(tail, kBridge);
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(hr)) { fail(hr); return; }
        initialized = true;
        // Godot pumps this STA. Chromium's renderer runs the original rAF loop
        // independently, including while Godot compiles its first materials.
        hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, profile.c_str(), nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [owner = weak_from_this()](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                    auto self = owner.lock();
                    if (!self) return S_OK;
                    if (FAILED(result) || !env) { self->fail(result); return S_OK; }
                    const auto created = env->CreateCoreWebView2Controller(self->window,
                        Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [owner](HRESULT status, ICoreWebView2Controller* view) -> HRESULT {
                                auto opening = owner.lock();
                                if (!opening) {
                                    if (view) view->Close();
                                    return S_OK;
                                }
                                if (FAILED(status) || !view) opening->fail(status);
                                else {
                                    const auto navigation = opening->navigate(view);
                                    if (FAILED(navigation)) opening->fail(navigation);
                                }
                                return S_OK;
                            }).Get());
                    if (FAILED(created)) self->fail(created);
                    return S_OK;
                }).Get());
        if (FAILED(hr)) fail(hr);
    }

    ~WindowOpening() override {
        if (controller) {
            controller->Close();
            controller.Reset();
        }
        if (initialized) CoUninitialize();
    }

    State poll() override {
        if (state != State::Starting && state != State::Playing) return state;
        if (IsIconic(window)) {
            last_message = Clock::now();
            return state;
        }
        if (controller) resize();
        if (Clock::now() - last_message > std::chrono::seconds(6)) fail(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        return state;
    }

    double seconds() const override {
        if (state != State::Playing) return last_seconds;
        return std::min(8., last_seconds + std::chrono::duration<double>(Clock::now() - last_message).count());
    }
    long failure_code() const override { return error; }
};
} // namespace

std::shared_ptr<HtmlOpening> HtmlOpening::open(int64_t window, const std::wstring& html, const std::wstring& profile) {
    auto opening = std::make_shared<WindowOpening>(reinterpret_cast<HWND>(window));
    opening->start(html, profile);
    return opening;
}
} // namespace moonflight
#endif
