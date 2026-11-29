#define NOMINMAX
#include <windows.h>
#include <imm.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

// The installed keyboard need not supply a Chinese IMM result string.
static std::wstring imeResult;
static LONG WINAPI readTestComposition(HIMC, DWORD kind, void* out, DWORD size) {
    if (kind != GCS_RESULTSTR) return 0;
    const DWORD bytes = static_cast<DWORD>(imeResult.size() * sizeof(wchar_t));
    if (out && bytes <= size) std::memcpy(out, imeResult.data(), bytes);
    return bytes;
}
static HKL WINAPI testKeyboardLayout(DWORD) { return reinterpret_cast<HKL>(0xe0010804ULL); }
static BOOL WINAPI testIsIme(HKL layout) { return layout == testKeyboardLayout(0); }
static unsigned immNameReads = 0;
static UINT WINAPI testDescription(HKL hkl, wchar_t* text, UINT count) {
    assert(testIsIme(hkl));
    ++immNameReads;
    const wchar_t* name = L"Legacy IME";
    return text ? lstrlenW(lstrcpynW(text, name, count)) : lstrlenW(name);
}
static UINT WINAPI testFileName(HKL hkl, wchar_t* text, UINT count) {
    assert(testIsIme(hkl));
    ++immNameReads;
    const wchar_t* name = L"C:\\Windows\\IMSC14.IME";
    return text ? lstrlenW(lstrcpynW(text, name, count)) : lstrlenW(name);
}
#define ImmGetDescriptionW testDescription
#define ImmGetIMEFileNameW testFileName
#undef NOMINMAX
#define GetKeyboardLayout testKeyboardLayout
#define ImmIsIME testIsIme
static bool candidateReadable = false;
static DWORD WINAPI readTestCandidate(HIMC, DWORD index, LPCANDIDATELIST out, DWORD size) {
    DWORD page[] = {32, 0, 1, 0, 0, 1, 28, 0x4f60};
    if (!candidateReadable || index != 0) return 0;
    if (out && size >= sizeof page) std::memcpy(out, page, sizeof page);
    return sizeof page;
}
#define ImmGetCandidateListW readTestCandidate
#define ImmGetCompositionStringW readTestComposition
// Reassert focus after the real SetFocus(nullptr) and before the production GetFocus readback.
static std::function<void()> afterClear;
#define TEST_AFTER_CLEAR() do { if (afterClear) afterClear(); } while (false)
#include "NativeIme.cpp"
#undef ImmGetCompositionStringW

#include "test_sink_alias.h"

static void testLockTeardown() {
    using Transition = State::Transition;
    for (const auto transition : {Transition::Detach, Transition::Stop, Transition::Gameplay}) {
        SinkAlias sink;
        Com<TextStore> store(new TextStore(nullptr, {}));
        s.thread = GetCurrentThreadId();
        s.store = store.get();
        s.store->AddRef();
        s.token = 1;
        assert(store->AdviseSink(__uuidof(ITextStoreACPSink), &sink, 0) == S_OK);
        sink.onGrant = [&] {
            HRESULT queued = E_FAIL;
            assert(store->RequestLock(TS_LF_READWRITE, &queued) == S_OK && queued == TS_S_ASYNC);
            if (transition == Transition::Detach) wndProc(nullptr, WM_KILLFOCUS, 0, 0, 0, 0);
            else if (transition == Transition::Stop) ImeStop();
            else assert(!ImeGameplay());
            assert(s.store == store.get()); // The provider is still executing under the grant.
            assert(store->RequestLock(TS_LF_READ, &queued) == TS_E_NOSERVICE && queued == TS_E_NOSERVICE);
        };
        HRESULT granted = E_FAIL;
        assert(store->RequestLock(TS_LF_READWRITE, &granted) == S_OK && granted == S_OK);
        assert(sink.grants == 1 && s.store == store.get());
        MSG message{};
        getMessage(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&message));
        assert(!s.store && !s.token && s.gameplayActive == (transition == Transition::Gameplay));
        assert(store->RequestLock(TS_LF_READWRITE, &granted) == TS_E_NOSERVICE && granted == TS_E_NOSERVICE);
        assert(store->UnadviseSink(&sink) == S_OK && sink.refs == 1);
        s = State{};
    }
}

static void testImmContextHandoff() {
    auto window = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    assert(window);
    const auto original = ImmContext(window).handle;
    const auto replacement = ImmCreateContext();
    assert(original && replacement && original != replacement);
    s.window = window;
    s.boundImm = original;
    s.imm = true;
    s.token = 1;
    imeResult = L"A";
    assert(captureImmResult() && s.pendingImm.text == imeResult);
    s.pendingImm = {};
    assert(ImmAssociateContext(window, replacement) == original);
    assert(!captureImmResult() && s.pendingImm.text.empty());
    assert(ImmAssociateContext(window, original) == replacement);
    assert(ImmDestroyContext(replacement));
    DestroyWindow(window);
    imeResult.clear();
    s = State{};
}

static void testCandidateImage() {
    assert(!candidateImage());
    assert(candidateImageSize(2048, 256) && candidateImageSize(1024, 512));
    assert(!candidateImageSize(0, 1) && !candidateImageSize(2049, 1) &&
           !candidateImageSize(1, 513) && !candidateImageSize(1025, 512));
    WNDCLASSW cls{};
    cls.lpszClassName = L"SoWB_Comp";
    cls.lpfnWndProc = [](HWND window, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
        if (msg == WM_PAINT || msg == WM_PRINT || msg == WM_PRINTCLIENT) {
            PAINTSTRUCT paint{};
            auto dc = msg == WM_PAINT ? BeginPaint(window, &paint) : reinterpret_cast<HDC>(w);
            SetPixelV(dc, 0, 0, RGB(1, 2, 3));
            SetPixelV(dc, 0, 1, RGB(4, 5, 6));
            if (msg == WM_PAINT) EndPaint(window, &paint);
            return 0;
        }
        return DefWindowProcW(window, msg, w, l);
    };
    assert(RegisterClassW(&cls));
    auto popup = [&] { return CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, cls.lpszClassName, L"",
                        WS_POPUP, 0, 0, 1, 2, nullptr, nullptr, nullptr, nullptr); };
    auto first = popup(), second = popup();
    assert(first && second && !sogouCandidatePopup());
    ShowWindow(first, SW_SHOWNOACTIVATE);
    UpdateWindow(first);
    assert(sogouCandidatePopup() == first && !candidateImage());
    auto frame = printCandidatePopup(first, 1, 2);
    assert((frame.argb == std::vector<unsigned char>{255,1,2,3,255,4,5,6}));
    ShowWindow(second, SW_SHOWNOACTIVATE);
    assert(!sogouCandidatePopup());
    DestroyWindow(first);
    DestroyWindow(second);
    assert(!sogouCandidatePopup() && UnregisterClassW(cls.lpszClassName, nullptr));
}

int main(int argc, char** argv) {
    _set_error_mode(_OUT_TO_STDERR);
    if (argc == 2 && std::strcmp(argv[1], "--image-only") == 0) { testCandidateImage(); return 0; }
    testLockTeardown();
    if (argc == 2 && std::strcmp(argv[1], "--lock-only") == 0) return 0;
    testImmContextHandoff();
    if (argc == 2 && std::strcmp(argv[1], "--imm-context-only") == 0) return 0;
    testCandidateImage();
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))); // The host owns its COM apartment.
    const HKL shared = testKeyboardLayout(0);
    TF_INPUTPROCESSORPROFILE profile{};
    profile.dwProfileType = TF_PROFILETYPE_KEYBOARDLAYOUT;
    profile.langid = 0x0804;
    profile.hkl = shared;
    const std::vector<std::wstring> legacy{L"Legacy IME", L"IMSC14.IME"};
    const auto ordinary = reinterpret_cast<HKL>(0x08040804);
    assert(*namesForProfile(resolveProfile(profile, shared)) == legacy);
    assert(*namesForProfile(activeProfile(shared)) == legacy && immNameReads == 4); // No profile manager.
    assert(!namesForProfile(resolveProfile(profile, ordinary)));
    profile.dwProfileType = TF_PROFILETYPE_INPUTPROCESSOR;
    profile.hkl = nullptr;
    profile.hklSubstitute = shared;
    profile.clsid.Data1 = 1;
    profile.guidProfile.Data1 = 2;
    assert(namesForProfile(resolveProfile(profile, shared))->empty() && immNameReads == 4);
    assert(!resolveProfile(profile, reinterpret_cast<HKL>(0x04090409)).dwProfileType);
    profile.langid = 0x0411;
    assert(*namesForProfile(resolveProfile(profile, shared)) == legacy);
    profile.langid = 0x0804;
    profile.hklSubstitute = ordinary;
    assert(resolveProfile(profile, shared).dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT);
    profile.hklSubstitute = shared;

    constexpr LRESULT stock = 71;
    static LPARAM hostImeFlags;
    static std::vector<WPARAM> hostCandidateEvents;
    WNDCLASSW cls{};
    cls.lpszClassName = L"WotImeRouteTest";
    cls.lpfnWndProc = [](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
        if (message == WM_IME_NOTIFY) hostCandidateEvents.push_back(w);
        if (message == WM_IME_NOTIFY || message == WM_IME_SETCONTEXT) hostImeFlags = l;
        if (message == WM_IME_CHAR || message == WM_KEYDOWN || message == WM_KEYUP || message == WM_IME_COMPOSITION ||
            message == WM_IME_NOTIFY || message == WM_IME_SETCONTEXT) return stock;
        return DefWindowProcW(window, message, w, l);
    };
    assert(RegisterClassW(&cls));
    HWND window = CreateWindowW(cls.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
                                0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(window);
    SetFocus(window);
    assert(ImeStart([] {}, [](unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int) { return 0; }));
    ImeTick();
    assert(ImeStatus() == 1);
    s.sample.token = 1;
    syncAttachment(shared, profile);
    const auto firstAttachment = s.attachment;
    assert(ImeStatus() == 2);
    syncAttachment(shared, profile);
    assert(s.attachment == firstAttachment);
    ++profile.guidProfile.Data1;
    const auto callback = s.commit;
    s.commit = [](unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int) {
        assert(false && "old TIP committed after a profile change"); return 0;
    };
    assert(!commit(Draft{L"stale", 5, 5, false})); // The synthetic bound TIP is not the OS active profile.
    s.commit = callback;
    syncAttachment(shared, profile);
    assert(ImeStatus() == 2 && s.attachment != firstAttachment);
    detach();
    const auto originalImm = ImmAssociateContext(window, nullptr);
    assert(originalImm && !ImmContext(window).handle);
    for (bool hostTakesOver : {false, true}) {
        Busy busy;
        s.sample.token = 1;
        syncAttachment(shared, resolveProfile({}, shared));
        assert(ImeStatus() == 3 && s.ownedImm && ImmContext(window).handle == s.ownedImm);
        if (hostTakesOver) assert(ImmAssociateContext(window, originalImm) == s.ownedImm);
        detach();
        assert(!s.ownedImm && ImmContext(window).handle == (hostTakesOver ? originalImm : nullptr));
    }
    // A game window can have an IME association while keyboard focus is on
    // a different TSF document for gameplay. Restore both independently.
    ITfDocumentMgr *windowDoc = nullptr, *gameplay = nullptr, *prior = nullptr;
    ITfDocumentMgr *initial = nullptr, *afterClose = nullptr;
    assert(s.manager && SUCCEEDED(s.manager->GetFocus(&initial)));
    s.token = 1;
    assert(attachTsf());
    detach();
    assert(SUCCEEDED(s.manager->GetFocus(&afterClose)) && afterClose == initial);
    release(afterClose);
    release(initial);
    assert(s.manager && SUCCEEDED(s.manager->CreateDocumentMgr(&windowDoc)));
    assert(SUCCEEDED(s.manager->CreateDocumentMgr(&gameplay)));
    assert(SUCCEEDED(s.manager->AssociateFocus(window, windowDoc, &prior)));
    assert(SUCCEEDED(s.manager->SetFocus(gameplay)));
    ITfThreadMgr* host = s.manager;
    host->AddRef();
    TfClientId hostId = 0;
    assert(SUCCEEDED(host->Activate(&hostId)));
    const HIMC chatContext = ImmContext(window).handle;
    assert(chatContext);
    s.token = 1;
    assert(attachTsf());
    {
        Busy nestedCallback;
        assert(!ImeGameplay());
        assert(!ImeStart(s.refresh, s.commit)); // A rejected nested start must leave teardown queued.
        assert(SUCCEEDED(host->SetFocus(windowDoc))); // Host handoff before the deferred detach.
    }
    assert(ImeStatus() == 5 && !s.hook && !s.manager);
    assert(ImeGameplay());
    DWORD_PTR subclassData = 0;
    // comctl32 v5 exposes GetWindowSubclass by ordinal on this Windows version.
    const auto getSubclass = reinterpret_cast<decltype(&GetWindowSubclass)>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"comctl32.dll"), MAKEINTRESOURCEA(411))));
    assert(getSubclass && !getSubclass(window, wndProc, SubclassId, &subclassData));
    assert(ImmContext(window).handle == chatContext);
    ITfDocumentMgr* restored = nullptr;
    assert(SUCCEEDED(host->GetFocus(&restored)) && restored == windowDoc);
    release(restored);
    assert(SUCCEEDED(host->SetFocus(gameplay)));
    for (WPARAM key : {WPARAM('W'), WPARAM('A'), WPARAM('S'), WPARAM('D'), WPARAM(VK_SHIFT), WPARAM(VK_RETURN)}) {
        for (UINT message : {WM_KEYDOWN, WM_KEYUP}) {
            const LPARAM bits = message == WM_KEYDOWN ? 1 : 0xc0000001u;
            assert(PostMessageW(window, message, key, bits));
            MSG event{};
            assert(GetMessageW(&event, window, message, message) > 0);
            assert(event.wParam == key && event.lParam == bits && DispatchMessageW(&event) == stock);
        }
    }
    assert(ImeStart([] {}, [](unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int) { return 0; }));
    assert(s.hook && ImeStatus() == 1 && ImmContext(window).handle == chatContext);
    assert(getSubclass(window, wndProc, SubclassId, &subclassData));
    assert(SUCCEEDED(s.manager->GetFocus(&restored)) && restored == gameplay);
    release(restored);
    s.token = 1;
    assert(attachTsf());
    // First W after chat closes runs through the production refresh/detach path.
    MSG move{window, WM_KEYDOWN, 'W', 1, 0, {0, 0}};
    handleKey(move);
    assert(SUCCEEDED(s.manager->GetFocus(&restored)) && restored == gameplay);
    release(restored);
    assert(move.message == WM_KEYDOWN && move.wParam == 'W' && !s.token);
    for (const auto key : std::wstring(L"WASD")) {
        for (const UINT message : {WM_KEYDOWN, WM_KEYUP}) {
            MSG event{window, message, static_cast<WPARAM>(key), 1, 0, {0, 0}};
            getMessage(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&event));
            assert(event.message == message && event.wParam == static_cast<WPARAM>(key));
            assert(DispatchMessageW(&event) == stock);
        }
    }
    assert(SUCCEEDED(s.manager->AssociateFocus(window, prior, &restored)) && restored == windowDoc);
    release(restored);
    // The host closes chat and takes focus inside the key-up snapshot callback.
    s.token = 1;
    assert(attachTsf());
    static ITfDocumentMgr* handoff = windowDoc;
    s.refresh = [] {
        assert(!ImeGameplay());
        assert(SUCCEEDED(s.manager->SetFocus(handoff)));
        s.sample.token = 1; // The snapshot already in flight belongs to the closed chat.
    };
    s.swallowed['W'] = true;
    MSG released{window, WM_KEYUP, 'W', 0xc0000001u, 0, {0, 0}};
    getMessage(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&released));
    assert(released.message == WM_KEYUP && released.wParam == 'W' && released.lParam == 0xc0000001u);
    assert(ImeStatus() == 5 && SUCCEEDED(host->GetFocus(&restored)) && restored == windowDoc);
    release(restored);
    // Battle entry precedes stock chat opening. The previous focus at attach is the chat, not gameplay.
    assert(ImmAssociateContext(window, nullptr) == chatContext);
    assert(SUCCEEDED(host->SetFocus(nullptr)));
    assert(ImeBattleBaseline());
    const auto closeChat = [&](bool reattach = false) {
        assert(SUCCEEDED(host->SetFocus(windowDoc)));
        assert(ImeStart([] {}, [](unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int) { return 0; }));
        s.token = 1;
        assert(attachTsf());
        if (reattach) {
            detach();
            assert(SUCCEEDED(host->SetFocus(gameplay)));
            s.token = 2;
            assert(attachTsf());
        }
        ITfDocumentMgr* plugin = nullptr;
        assert(SUCCEEDED(host->GetFocus(&plugin)) && plugin == s.document);
        assert(ImeGameplay()); // The original close handler can still run after this detach.
        return Com<ITfDocumentMgr>(plugin);
    };
    const auto expectHandoff = [](const char* expected) {
        const auto actual = ImeBattleHandoff();
        if (std::strcmp(actual, expected)) std::fprintf(stderr, "Wanted %s, got %s\n", expected, actual);
        assert(std::strcmp(actual, expected) == 0);
    };
    const auto expectFocus = [&](ITfDocumentMgr* expected) {
        ITfDocumentMgr* current = nullptr;
        assert(SUCCEEDED(host->GetFocus(&current)) && current == expected);
        release(current);
    };
    assert(std::string(ImeBattleHandoff()) == "no-attachment");
    closeChat(); // Stock chat may also have no context.
    expectFocus(windowDoc);
    assert(std::string(ImeBattleHandoff()) == "restored-chat");
    expectFocus(nullptr);
    {
        auto plugin = closeChat();
        assert(SUCCEEDED(host->SetFocus(plugin.get())));
        expectHandoff("restored-plugin");
        expectFocus(nullptr);
    }
    ITfDocumentMgr* reclaimed = windowDoc;
    const auto reclaim = [&] { assert(SUCCEEDED(host->SetFocus(reclaimed))); };
    closeChat();
    afterClear = reclaim;
    const std::string firstClear = ImeBattleHandoff();
    expectFocus(windowDoc);
    afterClear = nullptr;
    const std::string secondClear = ImeBattleHandoff();
    if (firstClear != "retry-chat" || secondClear != "restored-chat")
        std::fprintf(stderr, "Reclaimed chat: %s -> %s\n", firstClear.c_str(), secondClear.c_str());
    assert(firstClear == "retry-chat" && secondClear == "restored-chat");
    expectFocus(nullptr);
    for (bool usePlugin : {false, true}) {
        auto plugin = closeChat();
        auto* target = usePlugin ? plugin.get() : windowDoc;
        assert(SUCCEEDED(host->SetFocus(target)));
        reclaimed = target;
        afterClear = reclaim;
        expectHandoff("retry-chat");
        expectHandoff(usePlugin ? "plugin-reclaimed" : "chat-reclaimed");
        expectHandoff("no-attachment");
        expectFocus(target);
        plugin = closeChat();
        target = usePlugin ? plugin.get() : windowDoc;
        auto* other = usePlugin ? windowDoc : plugin.get();
        assert(SUCCEEDED(host->SetFocus(target)));
        reclaimed = other;
        expectHandoff("replaced-foreign"); // Even another recognised document is a change of ownership.
        expectFocus(other);
        expectHandoff("no-attachment");
    }
    auto pluginOnRetry = closeChat();
    reclaimed = windowDoc;
    expectHandoff("retry-chat");
    assert(SUCCEEDED(host->SetFocus(pluginOnRetry.get())));
    expectHandoff("foreign");
    expectFocus(pluginOnRetry.get());
    closeChat();
    afterClear = [&] { closeChat(); };
    expectHandoff("round-changed");
    afterClear = nullptr;
    expectHandoff("restored-chat"); // The new round retained its own identities.
    closeChat();
    afterClear = [&] { ImeBattleEnd(); reclaim(); };
    expectHandoff("round-changed");
    afterClear = nullptr;
    expectHandoff("no-baseline");
    expectFocus(windowDoc);
    assert(SUCCEEDED(host->SetFocus(nullptr)) && ImeBattleBaseline());
    closeChat(true);
    expectFocus(gameplay);
    expectHandoff("foreign"); // The intermediate focus must not replace the original stock chat.
    closeChat(true);
    assert(SUCCEEDED(host->SetFocus(windowDoc)));
    expectHandoff("restored-chat");
    expectFocus(nullptr);
    closeChat();
    assert(SUCCEEDED(host->SetFocus(gameplay)));
    assert(std::string(ImeBattleHandoff()) == "foreign");
    expectFocus(gameplay);
    assert(SUCCEEDED(host->SetFocus(windowDoc)));
    assert(std::string(ImeBattleHandoff()) == "no-attachment"); // Already consumed.
    expectFocus(windowDoc);

    ITfContext *chatTop = nullptr, *newTop = nullptr;
    TfEditCookie cookie;
    assert(SUCCEEDED(windowDoc->CreateContext(hostId, 0, nullptr, &chatTop, &cookie)));
    assert(SUCCEEDED(windowDoc->Push(chatTop)));
    closeChat();
    assert(std::string(ImeBattleHandoff()) == "restored-chat");
    expectFocus(nullptr);
    closeChat();
    assert(SUCCEEDED(windowDoc->CreateContext(hostId, 0, nullptr, &newTop, &cookie)));
    afterClear = [&] { reclaim(); assert(SUCCEEDED(windowDoc->Push(newTop))); };
    expectHandoff("replaced-context");
    expectHandoff("no-attachment");
    expectFocus(windowDoc);
    afterClear = nullptr;
    assert(SUCCEEDED(windowDoc->Pop(0)));
    closeChat();
    afterClear = reclaim;
    expectHandoff("retry-chat");
    afterClear = nullptr;
    assert(SUCCEEDED(windowDoc->Push(newTop)));
    assert(std::string(ImeBattleHandoff()) == "foreign-context");
    expectFocus(windowDoc);
    assert(SUCCEEDED(windowDoc->Pop(TF_POPF_ALL)));
    release(newTop);
    release(chatTop);

    closeChat();
    ImmAssociateContext(window, chatContext);
    assert(SUCCEEDED(host->SetFocus(windowDoc)));
    assert(std::string(ImeBattleHandoff()) == "host-himc");
    expectFocus(windowDoc);
    closeChat();
    ImeBattleEnd();
    assert(std::string(ImeBattleHandoff()) == "no-baseline");
    expectFocus(windowDoc);
    assert(ImmAssociateContext(window, nullptr) == chatContext);
    assert(SUCCEEDED(host->SetFocus(windowDoc)));
    assert(!ImeBattleBaseline()); // A populated gameplay baseline is outside the measured case.
    ImmAssociateContext(window, chatContext);
    release(prior);
    release(gameplay);
    release(windowDoc);
    ImeStop();
    assert(ImeStatus() == 0);

    assert(ImeGameplay() && ImeStatus() == 5 && !s.hook && !s.manager && ImmContext(window).handle == chatContext);
    ImeStop();
    assert(ImmContext(window).handle == chatContext && ImeStatus() == 0);
    host->Deactivate();
    host->Release();

    std::wstring longText(1024, L'x');
    int rects[] = {20, 20, 20, 40, 10, 10, 100, 100};
    updateSnapshot(1, longText.data(), longText.size(), 1, 2, true, rects);
    const auto* buffer = s.sample.draft.text.data();
    rects[3] = 50;
    updateSnapshot(1, longText.data(), longText.size(), 1, 2, true, rects);
    assert(s.sample.token == 1 && s.sample.draft.text.data() == buffer && s.sample.rects[3] == 50);
    updateSnapshot(1, L"\U0001f600", 2, 1, 1, false, rects);
    assert(!s.sample.token);

    s.window = window;
    assert(foreground() && SetWindowSubclass(window, wndProc, SubclassId, 0));
    s.refresh = [] {
        // Flash can synchronously dispatch a message before supplying its new snapshot.
        assert(SendMessageW(s.window, WM_IME_CHAR, 'x', 0) == stock);
    };
    for (UINT message : {WM_IME_CHAR, WM_IME_COMPOSITION, WM_IME_NOTIFY, WM_KEYDOWN, WM_IME_SETCONTEXT}) {
        s.token = s.sample.token = 1;
        s.immListMask = 1;
        WPARAM w = message == WM_IME_NOTIFY ? IMN_CLOSECANDIDATE : VK_PROCESSKEY;
        if (message != WM_KEYDOWN && message != WM_IME_SETCONTEXT) {
            MSG msg{window, message, w, 1, 0, {0, 0}};
            getMessage(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&msg));
            assert(msg.message == message && msg.wParam == w && msg.lParam == 1);
        }
        s.token = s.sample.token = 1;
        s.immListMask = 1;
        assert(SendMessageW(window, message, w, 1) == stock);
    }
    s.refresh = [] { s.sample.token = 1; };
    s.token = 1;
    // Even while editing, the host needs the real context and input-mode changes.
    for (const WPARAM change : {IMN_SETOPENSTATUS, IMN_SETCONVERSIONMODE})
        assert(SendMessageW(window, WM_IME_NOTIFY, change, 0) == stock);
    s.imm = true;
    assert(SendMessageW(window, WM_IME_SETCONTEXT, TRUE, ISC_SHOWUIALL) == stock);
    assert(static_cast<DWORD>(hostImeFlags) == (ISC_SHOWUIALL & ~ISC_SHOWUICOMPOSITIONWINDOW));
    s.boundImm = ImmContext(window).handle;
    assert(s.boundImm);
    s.immListMask = 1;
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_CLOSECANDIDATE, 1) == 0);
    s.immListMask = 1;
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_CLOSECANDIDATE, 3) == stock && hostImeFlags == 2);
    candidateReadable = false;
    hostCandidateEvents.clear();
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_OPENCANDIDATE, 1) == stock);
    candidateReadable = true;
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_CHANGECANDIDATE, 1) == stock);
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_CLOSECANDIDATE, 1) == stock);
    assert((hostCandidateEvents == std::vector<WPARAM>{IMN_OPENCANDIDATE, IMN_CHANGECANDIDATE, IMN_CLOSECANDIDATE}));
    hostCandidateEvents.clear();
    assert(!s.immComposing);
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_OPENCANDIDATE, 1) == 0);
    sampleCandidateUI();
    assert(s.candidates.labels == std::vector<std::wstring>{L"\u4f60"});
    candidateReadable = false;
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_CHANGECANDIDATE, 1) == stock);
    assert(SendMessageW(window, WM_IME_NOTIFY, IMN_CLOSECANDIDATE, 1) == stock);
    assert((hostCandidateEvents == std::vector<WPARAM>{IMN_OPENCANDIDATE, IMN_CHANGECANDIDATE, IMN_CLOSECANDIDATE}));
    s.immComposing = false;
    s.imm = false;
    MSG owned{window, WM_IME_CHAR, 'x', 0, 0, {0, 0}};
    getMessage(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&owned));
    assert(owned.message == WM_NULL && SendMessageW(window, WM_IME_CHAR, 'x', 0) == 0);
    static bool refreshing = false;
    static int commits = 0;
    s.imm = true;
    s.base = s.sample.draft = Draft{L"abc", 1, 2, true};
    s.keyboard = GetKeyboardLayout(0);
    s.boundProfile = activeProfile(s.keyboard);
    s.boundImm = ImmContext(window).handle;
    assert(ImmContext(window).handle);
    s.commit = [](unsigned token, const wchar_t* before, int first, int last, int leading,
                  const wchar_t* after, int caret, int end, int reversed) {
        assert(!refreshing && token == 1 && std::wstring(before) == L"abc");
        assert(first == 1 && last == 2 && leading && std::wstring(after) == L"a\u4f60c");
        assert(caret == 2 && end == 2 && !reversed);
        ++commits;
        imeResult = L"\u4f60";
        assert(SendMessageW(s.window, WM_IME_COMPOSITION, 0, GCS_RESULTSTR) == 0);
        imeResult.clear();
        return 1;
    };
    s.refresh = [] {
        assert(!refreshing);
        refreshing = true;
        s.sample.token = 1;
        SendMessageW(s.window, WM_IME_STARTCOMPOSITION, 0, 0);
        assert(s.immComposing);
        s.immListMask = 1;
        imeResult = L"\u4f60";
        SendMessageW(s.window, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
        imeResult.clear(); // The HIMC bytes are only available during the message.
        SendMessageW(s.window, WM_IME_ENDCOMPOSITION, 0, 0);
        assert(!commits);
        refreshing = false;
    };
    assert(SendMessageW(window, WM_IME_CHAR, 'x', 0) == 0);
    assert(commits == 1 && !s.immComposing && !s.immListMask);
    static const Draft original{L"abc", 1, 2, true};
    s.commit = [](unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int) {
        assert(false && "stale result committed");
        return 0;
    };
    s.refresh = [] { s.sample.token = 1; };
    s.base = s.sample.draft = original; // Old selection reappears after the commit callback returned.
    SendMessageW(window, WM_IME_CHAR, 'x', 0);
    enum class Invalidated { Text, Selection, Direction, Token, Reattach, Capacity };
    static Invalidated scenario;
    for (auto value : {Invalidated::Text, Invalidated::Selection, Invalidated::Direction,
                       Invalidated::Token, Invalidated::Reattach, Invalidated::Capacity}) {
        scenario = value;
        s.imm = true;
        s.token = 1;
        s.base = s.sample.draft = original;
        s.refresh = [] {
            s.sample.token = 1;
            imeResult.assign(scenario == Invalidated::Capacity ? TextStore::Capacity : 1, L'x');
            SendMessageW(s.window, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
            imeResult.clear();
            switch (scenario) {
            case Invalidated::Text: s.sample.draft.text = L"def"; break;
            case Invalidated::Selection: s.sample.draft.last = 3; break;
            case Invalidated::Direction: s.sample.draft.leading = false; break;
            case Invalidated::Token: s.sample.token = 2; break;
            case Invalidated::Reattach: detach(); s.imm = true; s.token = 1; break;
            case Invalidated::Capacity: break;
            }
        };
        SendMessageW(window, WM_IME_CHAR, 'x', 0);
    }
    s.imm = true;
    s.base = s.sample.draft = original;
    s.refresh = [] {
        s.sample.token = 1;
        imeResult = L"B";
        SendMessageW(s.window, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
        imeResult.clear();
    };
    s.commit = [](unsigned, const wchar_t*, int, int, int, const wchar_t* after, int, int, int) {
        assert(std::wstring(after) == L"aABc");
        ++commits;
        return 1;
    };
    imeResult = L"A";
    MSG result{window, WM_IME_COMPOSITION, 0, GCS_RESULTSTR, 0, {0, 0}};
    getMessage(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&result));
    assert(result.message == WM_NULL && commits == 2);
    DispatchMessageW(&result);
    assert(commits == 2);
    s.refresh = [] {
        s.sample.token = 1;
        s.sample.draft = s.base;
        SendMessageW(s.window, WM_IME_ENDCOMPOSITION, 0, 0);
    };
    SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
    assert(!s.immComposing);
    // Host takes the HIMC after capture but before the outer callback can commit.
    const auto originalHimc = s.boundImm;
    const auto replacement = ImmCreateContext();
    assert(originalHimc && replacement && originalHimc != replacement);
    s.commit = [](unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int) {
        assert(false && "committed after the host replaced the HIMC"); return 0;
    };
    {
        Busy outer;
        imeResult = L"X";
        assert(SendMessageW(window, WM_IME_COMPOSITION, 0, GCS_RESULTSTR) == 0);
        assert(s.pendingImm.text == imeResult);
        assert(ImmAssociateContext(window, replacement) == originalHimc);
    }
    assert(!s.token && ImmAssociateContext(window, originalHimc) == replacement);
    assert(ImmDestroyContext(replacement));
    DestroyWindow(window);
    CoUninitialize();
    std::puts("Battle TSF handoff and queued, sent and nested IMM routing passed");
}
