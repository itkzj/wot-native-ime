#define NOMINMAX
#if !defined(TEST_CANDIDATE_UI) && !defined(TEST_IME_ROUTING)
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#endif
#include "TextStore.h"
#include "CandidateList.h"
#include "BattleFocus.h"
#include "CandidateImage.h"
#include <array>
#include <commctrl.h>
#include <cstring>
#include <imm.h>
#include <memory>
#include <new>
#include <utility>
#include <vector>

using Refresh = void (WINAPI*)();
using Commit = int (WINAPI*)(unsigned, const wchar_t*, int, int, int, const wchar_t*, int, int, int);

namespace {
constexpr UINT_PTR SubclassId = 1;
constexpr unsigned ImeKeyCount = 256;

struct Snapshot {
    unsigned token = 0;
    Draft draft;
    std::array<int, 8> rects{};
};

struct CandidatePage {
    int selection = -1;
    std::vector<std::wstring> labels;
    std::wstring preedit;
};

class CandidateSink;

struct State {
    DWORD thread = 0;
    HWND window = nullptr;
    enum class Transition { None, Detach, Gameplay, Stop } pending = Transition::None;
    bool gameplayActive = false;
    HHOOK hook = nullptr;
    Refresh refresh = nullptr;
    Commit commit = nullptr;
    ITfThreadMgr* manager = nullptr;
    ITfKeystrokeMgr* keys = nullptr;
    ITfInputProcessorProfileMgr* profiles = nullptr;
    ITfInputProcessorProfiles* languageProfiles = nullptr;
    TF_INPUTPROCESSORPROFILE namedProfile{}, boundProfile{};
    HIMC boundImm = nullptr, ownedImm = nullptr;
    std::vector<std::wstring> profileNames;
    ITfDocumentMgr* document = nullptr;
    ITfDocumentMgr* previous = nullptr;
    ITfContext* context = nullptr;
    CandidatePage candidates, immCandidates;
    CandidateImage image;
    CandidateSink* uiSink = nullptr;
    ITfSource* uiSource = nullptr;
    DWORD uiCookie = TF_INVALID_COOKIE, keyTraceCookie = TF_INVALID_COOKIE;
    struct Rollover {
        WPARAM key = 0;
        std::wstring expectedText;
        LONG caret = 0;
        bool released = false, committed = false;
    } rollover;
    DWORD immListMask = 0;
    bool readingImm = false;
    TextStore* store = nullptr;
    TfClientId client = 0;
    bool coInitialized = false, activated = false;
    bool busy = false, imm = false, immComposing = false;
    unsigned immLifecycle = 0;
    bool attachFailed = false;
    unsigned token = 0, attachment = 0;
    HKL keyboard = nullptr;
    Draft base;
    struct PendingImm {
        unsigned attachment = 0;
        Draft before;
        std::wstring text;
    } pendingImm;
    Snapshot sample;
    std::array<bool, ImeKeyCount> swallowed{};
};
thread_local State s;
struct Busy {
    const bool previous = s.busy;
    Busy() { s.busy = true; }
    ~Busy();
};

constexpr unsigned MaxCandidateRows = 16;
constexpr DWORD MaxCandidateBytes = 64 * 1024;

bool readImmPage(const void* buffer, DWORD bytes, CandidatePage& page) {
    constexpr auto header = offsetof(CANDIDATELIST, dwOffset);
    CANDIDATELIST list{};
    if (bytes < sizeof list) return false;
    std::memcpy(&list, buffer, sizeof list);
    if (list.dwSize > bytes || list.dwSize < sizeof list ||
        (list.dwStyle == IME_CAND_CODE && list.dwCount == 1) ||
        list.dwCount > (list.dwSize - header) / sizeof(DWORD) ||
        list.dwPageStart >= list.dwCount || !list.dwPageSize) return false;
    const auto* data = static_cast<const unsigned char*>(buffer);
    const auto strings = header + list.dwCount * sizeof(DWORD);
    const DWORD first = list.dwPageStart;
    const DWORD rows = std::min(list.dwCount - first, list.dwPageSize);
    if (rows > MaxCandidateRows) return false;
    page.labels.reserve(rows);
    for (DWORD row = 0; row < rows; ++row) {
        DWORD offset = 0;
        std::memcpy(&offset, data + header + (first + row) * sizeof(DWORD), sizeof offset);
        if (offset < strings || offset >= list.dwSize || offset % sizeof(wchar_t)) return false;
        std::wstring text;
        bool terminated = false;
        while (list.dwSize - offset >= sizeof(wchar_t) && text.size() <= 256) {
            wchar_t character;
            std::memcpy(&character, data + offset, sizeof character);
            offset += sizeof character;
            if (!character) { terminated = true; break; }
            text.push_back(character);
        }
        if (!terminated || text.empty()) return false;
        page.labels.push_back(std::move(text));
    }
    if (list.dwSelection >= first && list.dwSelection - first < rows)
        page.selection = static_cast<int>(list.dwSelection - first);
    return true;
}

enum class PageStatus { Ready, Empty, Unavailable, MissingLabel, Invalid };

PageStatus readCandidatePage(ITfCandidateListUIElement& list, CandidatePage& page) {
    UINT count = 0, pageCount = 0, current = 0;
    if (list.GetCount(&count) != S_OK) return PageStatus::Unavailable;
    if (!count) return PageStatus::Empty;
    const HRESULT sizeResult = list.GetPageIndex(nullptr, 0, &pageCount);
    if ((sizeResult != S_OK && sizeResult != S_FALSE) || !pageCount || pageCount > 1024 ||
        list.GetCurrentPage(&current) != S_OK || current >= pageCount) return PageStatus::Invalid;
    // Metasequoia needs a spare slot. Palm can fill the indices and still return S_FALSE.
    const UINT missing = UINT_MAX;
    std::vector<UINT> offsets(pageCount + 1, missing);
    const UINT expected = pageCount;
    const HRESULT indexResult = list.GetPageIndex(offsets.data(), expected + 1, &pageCount);
    if ((indexResult != S_OK && indexResult != S_FALSE) || pageCount != expected)
        return PageStatus::Invalid;
    offsets.resize(pageCount);
    if (offsets.front() != 0 || offsets.back() == missing ||
        std::adjacent_find(offsets.begin(), offsets.end(), std::greater_equal<UINT>()) != offsets.end())
        return PageStatus::Invalid;
    const UINT first = offsets[current], last = current + 1 < pageCount ? offsets[current + 1] : count;
    // Some TIPs enumerate future page offsets beyond the rows accessible via GetString.
    if (first >= last || last > count || last - first > MaxCandidateRows) return PageStatus::Invalid;
    UINT selected = 0;
    if (list.GetSelection(&selected) == S_OK && selected >= first && selected < last)
        page.selection = static_cast<int>(selected - first);
    page.labels.reserve(last - first);
    for (UINT index = first; index < last; ++index) {
        BSTR text = nullptr;
        const HRESULT result = list.GetString(index, &text);
        const std::unique_ptr<wchar_t, decltype(&SysFreeString)> owned(text, SysFreeString);
        // Wrong input can leave a valid page with an unreadable row until the next edit.
        if (result == E_FAIL) return PageStatus::MissingLabel;
        if (result != S_OK) return PageStatus::Unavailable;
        UINT length = text ? SysStringLen(text) : 0;
        // Bingling counts the terminating NUL in its BSTR length.
        if (length && text[length - 1] == L'\0') --length;
        if (!length || length > 256 || std::wmemchr(text, L'\0', length)) return PageStatus::Invalid;
        page.labels.emplace_back(text, length);
    }
    return PageStatus::Ready;
}

// TSF already writes the transient text to our own store. Only expose the replacement
// of the original selection when the surrounding committed text is still intact.
std::wstring compositionText(const Draft& base, const TextStore& store) {
    if (!store.composing) return {};
    const auto& text = store.draft.text;
    const auto start = static_cast<size_t>(base.first);
    const auto suffix = base.text.size() - base.last;
    if (text.size() < start + suffix || text.compare(0, start, base.text, 0, start) ||
        text.compare(text.size() - suffix, suffix, base.text, base.last, suffix)) return {};
    return text.substr(start, text.size() - start - suffix);
}

bool foreground() { return s.window && gameWindow() == s.window; }

bool focusedDocument() {
    if (!s.manager || !s.document || !s.context || GetFocus() != s.window || !foreground()) return false;
    ITfDocumentMgr* doc = nullptr;
    ITfContext* top = nullptr;
    const bool owns = s.manager->GetFocus(&doc) == S_OK && doc && sameCom(doc, s.document) &&
                      doc->GetTop(&top) == S_OK && top && sameCom(top, s.context);
    release(top);
    release(doc);
    return owns;
}

bool sogouWubi() {
    constexpr GUID processor = {0xe7ea138f, 0x69f8, 0x11d7, {0xa6, 0xea, 0, 6, 0x5b, 0x84, 0x43, 0x10}};
    constexpr GUID profile = {0xe7ea1390, 0x69f8, 0x11d7, {0xa6, 0xea, 0, 6, 0x5b, 0x84, 0x43, 0x11}};
    return s.boundProfile.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && s.boundProfile.langid == 0x0804 &&
           s.boundProfile.clsid == processor && s.boundProfile.guidProfile == profile;
}

bool uiLess() {
    ITfThreadMgrEx* raw = nullptr;
    if (s.manager->QueryInterface(IID_PPV_ARGS(&raw)) != S_OK || !raw) return false;
    Com<ITfThreadMgrEx> manager(raw);
    DWORD flags = 0;
    return manager->GetActiveFlags(&flags) == S_OK && (flags & TF_TMAE_UIELEMENTENABLEDONLY);
}

bool modifiedKey() {
    for (auto key : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN})
        if (GetKeyState(key) < 0) return true;
    return (GetKeyState(VK_CAPITAL) & 1) != 0;
}

class CandidateSink final : public ITfUIElementSink, public ITfKeyTraceEventSink {
    ULONG refs = 1;
    unsigned revision = 0;
    enum class Owner { Pending, Overlay, Native, Unconfirmed };
    struct List { DWORD id; Owner owner; CandidatePage page; };
    std::vector<List> lists;
    bool active() const { return s.uiSink == this && s.token && s.document && s.store; }
    auto find(DWORD id) { return std::find_if(lists.begin(), lists.end(), [id](const List& list) { return list.id == id; }); }
    Com<ITfCandidateListUIElement> candidate(DWORD id) const {
        ITfUIElementMgr* manager = nullptr;
        if (s.manager->QueryInterface(IID_PPV_ARGS(&manager)) != S_OK) return {};
        Com<ITfUIElementMgr> ui(manager);
        ITfUIElement* element = nullptr;
        if (ui->GetUIElement(id, &element) != S_OK || !element) return {};
        Com<ITfUIElement> owned(element);
        ITfCandidateListUIElement* raw = nullptr;
        if (element->QueryInterface(candidateListId, reinterpret_cast<void**>(&raw)) != S_OK || !raw) return {};
        Com<ITfCandidateListUIElement> list(raw);
        ITfDocumentMgr* owner = nullptr;
        auto hr = list->GetDocumentMgr(&owner);
        // Some TIPs publish the page but leave its document accessor unimplemented.
        if (hr == E_NOTIMPL && !owner && active() && s.store->composing && foreground()) {
            hr = s.manager->GetFocus(&owner);
            if (hr == S_OK && owner) {
                ITfContext* top = nullptr;
                hr = owner->GetTop(&top);
                Com<ITfContext> context(top);
                if (!top || !sameCom(top, s.context)) hr = E_FAIL;
            }
        }
        Com<ITfDocumentMgr> document(owner);
        if (hr != S_OK || !owner || !active()) return {};
        s.document->AddRef();
        const Com<ITfDocumentMgr> expected(s.document);
        return sameCom(owner, expected.get()) ? std::move(list) : nullptr;
    }
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == IID_IUnknown || iid == __uuidof(ITfUIElementSink)) *out = static_cast<ITfUIElementSink*>(this);
        else if (iid == __uuidof(ITfKeyTraceEventSink)) *out = static_cast<ITfKeyTraceEventSink*>(this);
        else return E_NOINTERFACE;
        AddRef(); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnKeyTraceDown(WPARAM key, LPARAM flags) override {
        if (!active()) return S_OK;
        s.rollover = {}; // Every subsequent key, including autorepeat, supersedes this transition.
        if (s.keyTraceCookie == TF_INVALID_COOKIE || key < 'A' || key > 'Z' || (flags & 0x60000000) ||
            LOWORD(flags) != 1 || !s.store->composing || s.token != s.sample.token ||
            s.pending != State::Transition::None || modifiedKey()) return S_OK;
        try {
            const auto code = compositionText(s.base, *s.store);
            if (code.size() != 4 || !std::all_of(code.begin(), code.end(), [](wchar_t c) { return c >= L'a' && c <= L'z'; })) return S_OK;
            const auto prior = page();
            if (prior.labels.empty() || !focusedDocument()) return S_OK;
            const auto& first = prior.labels.front();
            s.rollover.expectedText = s.base.text;
            s.rollover.expectedText.replace(s.base.first, s.base.last - s.base.first, first);
            s.rollover.caret = s.base.first + static_cast<LONG>(first.size());
            s.rollover.key = key;
        } catch (const std::bad_alloc&) { s.rollover = {}; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnKeyTraceUp(WPARAM key, LPARAM) override {
        if (active() && s.rollover.key) {
            if (key == s.rollover.key) s.rollover.released = true;
            else s.rollover = {};
        }
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { const auto n = --refs; if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE BeginUIElement(DWORD id, BOOL* show) override {
        if (!show) return E_POINTER;
        *show = TRUE; // Windows initializes this output to FALSE, even under ordinary Activate().
        if (!active()) return S_OK;
        AddRef();
        const Com<CandidateSink> self(this);
        const auto before = ++revision;
        try {
            auto list = candidate(id);
            if (!list) return S_OK;
            CandidatePage page;
            const auto status = readCandidatePage(*list, page);
            if (active() && before == revision && find(id) == lists.end()) {
                const auto owner = status == PageStatus::Ready ? Owner::Overlay :
                                   status == PageStatus::Empty ? Owner::Pending : Owner::Native;
                lists.push_back({id, owner, status == PageStatus::Ready ? std::move(page) : CandidatePage{}});
                *show = owner == Owner::Native;
            }
        } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateUIElement(DWORD id) override {
        if (!active()) return S_OK;
        const auto current = find(id);
        if (current == lists.end() || current->owner == Owner::Native || current->owner == Owner::Unconfirmed) return S_OK;
        AddRef();
        const Com<CandidateSink> self(this);
        const auto before = ++revision;
        current->page = {};
        try {
            auto list = candidate(id);
            CandidatePage next;
            if (!list || !active() || before != revision) return S_OK;
            const auto status = readCandidatePage(*list, next);
            if (!active() || before != revision) return S_OK;
            if (status == PageStatus::Ready) {
                current->owner = Owner::Overlay;
                current->page = std::move(next);
            } else if (status == PageStatus::Empty) {
                current->owner = Owner::Pending; // A valid empty update can precede the first filled page.
            } else if (status == PageStatus::Invalid || current->owner == Owner::Pending) {
                // Retire this ID before calling into the TIP: Show can synchronously update or end it.
                current->owner = Owner::Unconfirmed;
                BOOL shown = FALSE;
                auto hr = list->IsShown(&shown);
                if (active() && before == revision && (hr != S_OK || !shown)) {
                    hr = list->Show(TRUE);
                    if (hr == S_OK && active() && before == revision) hr = list->IsShown(&shown);
                }
                if (hr == S_OK && shown && active() && before == revision) current->owner = Owner::Native;
            } else if (status == PageStatus::Unavailable) {
                current->owner = Owner::Pending; // Allow a transient read failure; two failed updates give the UI back.
            }
        } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EndUIElement(DWORD id) override {
        ++revision; // Invalidate an in-flight read even if Begin has not yet recorded this ID.
        const auto current = find(id);
        if (current != lists.end()) lists.erase(current);
        return S_OK;
    }
    bool hasElements() const { return !lists.empty(); }
    bool nativePage() const {
        return std::any_of(lists.begin(), lists.end(), [](const List& list) {
            return list.owner == Owner::Native || list.owner == Owner::Unconfirmed;
        });
    }
    CandidatePage page() const {
        const auto ready = std::find_if(lists.rbegin(), lists.rend(), [](const List& list) { return !list.page.labels.empty(); });
        return ready != lists.rend() ? ready->page : CandidatePage{};
    }
};

void subscribeCandidates() {
    if (s.manager->QueryInterface(IID_PPV_ARGS(&s.uiSource)) != S_OK) return;
    s.uiSink = new (std::nothrow) CandidateSink;
    if (!s.uiSink || s.uiSource->AdviseSink(__uuidof(ITfUIElementSink), static_cast<ITfUIElementSink*>(s.uiSink), &s.uiCookie) != S_OK) {
        s.uiCookie = TF_INVALID_COOKIE;
        release(s.uiSink);
        release(s.uiSource);
    } else if (sogouWubi() && uiLess()) {
        if (s.uiSource->AdviseSink(__uuidof(ITfKeyTraceEventSink), static_cast<ITfKeyTraceEventSink*>(s.uiSink), &s.keyTraceCookie) != S_OK)
            s.keyTraceCookie = TF_INVALID_COOKIE;
    }
}

void unsubscribeCandidates() {
    auto* sink = std::exchange(s.uiSink, nullptr); // Late callbacks cannot claim the next session.
    s.rollover = {};
    if (s.uiSource && s.keyTraceCookie != TF_INVALID_COOKIE)
        s.uiSource->UnadviseSink(std::exchange(s.keyTraceCookie, TF_INVALID_COOKIE));
    if (s.uiSource && s.uiCookie != TF_INVALID_COOKIE)
        s.uiSource->UnadviseSink(std::exchange(s.uiCookie, TF_INVALID_COOKIE));
    release(s.uiSource);
    release(sink);
}

std::wstring immText(HIMC handle, DWORD kind) {
    if (!handle) return {};
    const LONG bytes = ImmGetCompositionStringW(handle, kind, nullptr, 0);
    if (bytes <= 0 || bytes > TextStore::Capacity * 2 || bytes % 2 != 0) return {};
    std::wstring text(bytes / 2, L'\0');
    if (ImmGetCompositionStringW(handle, kind, text.data(), bytes) != bytes ||
        text.find(L'\0') != std::wstring::npos) return {};
    return text;
}

void sampleCandidateUI() {
    CandidatePage next;
    if (s.store) {
        if (s.uiSink) next = s.uiSink->page();
        if (!next.labels.empty() || !s.uiSink || !s.uiSink->nativePage())
            next.preedit = compositionText(s.base, *s.store);
    } else if (s.imm) {
        if (s.immListMask) next = s.immCandidates;
        if (s.immComposing) {
            const ImmContext imc(s.window);
            next.preedit = immText(imc.handle, GCS_COMPSTR);
        }
    }
    if (!next.labels.empty()) s.image = {};
    s.candidates = std::move(next);
}

#ifdef TEST_CANDIDATE_UI
}

bool testImmCandidatePage(const void* buffer, DWORD bytes, bool valid) {
    CandidatePage page;
    if (!valid) return !readImmPage(buffer, bytes, page);
    return readImmPage(buffer, bytes, page) && page.selection == 1 &&
           page.labels == std::vector<std::wstring>{L"\u4f60", L"\u597d"};
}

bool testImmPreview() {
    s.imm = true;
    s.immComposing = true;
    s.immListMask = 1;
    s.immCandidates.labels = {L"\u4f60\u597d"};
    sampleCandidateUI();
    const bool shown = s.candidates.labels == s.immCandidates.labels;
    s.immComposing = false;
    sampleCandidateUI();
    const bool withoutComposition = s.candidates.labels == s.immCandidates.labels && s.candidates.preedit.empty();
    s.immListMask = 0;
    sampleCandidateUI();
    const bool closed = s.candidates.labels.empty();
    s = State{};
    return shown && withoutComposition && closed;
}

std::wstring testPreedit(const Draft& base, TextStore* store) {
    return compositionText(base, *store);
}

ITfUIElementMgr* startCandidateTest(HWND window, ITfThreadMgr* manager, ITfDocumentMgr* document,
                                   ITfContext* context, TextStore* store, ITfUIElementSink*& sink) {
    s.window = window;
    s.context = context;
    s.manager = manager;
    s.document = document;
    s.store = store;
    s.token = 1;
    subscribeCandidates();
    ITfUIElementMgr* ui = nullptr;
    sink = s.uiSink;
    if (sink) manager->QueryInterface(IID_PPV_ARGS(&ui));
    return ui;
}

bool sampledPageIs(const std::vector<std::wstring>& labels, int selection) {
    sampleCandidateUI();
    return s.candidates.labels == labels && s.candidates.selection == selection;
}

void endCandidateTest() {
    unsubscribeCandidates();
    s = State{};
}
#else
thread_local BattleFocus battle;

void ImeBattleEnd() { battle.endBattle(); }
bool ImeBattleBaseline() { return battle.observeBaseline([] { return s.busy || s.thread; }); }
const char* ImeBattleHandoff() { return battle.handoff(!s.busy && !s.thread && s.gameplayActive); }

void clearImmCandidates();

bool grantingLock() { return s.store && s.store->grantingLock(); }

void deferTransition(State::Transition next) {
    if (next != State::Transition::Detach || s.pending == State::Transition::None) s.pending = next;
    if (s.store) s.store->retire();
}

void detach() {
    if (!s.token && !s.store && !s.document) return;
    s.token = 0;
    if (s.store) s.store->retire();
    s.image = {};
    s.pendingImm = {};
    unsubscribeCandidates();
    s.candidates = CandidatePage{};
    clearImmCandidates();
    ++s.attachment;
    if (s.immComposing) {
        s.immComposing = false;
        if (auto imc = ImmGetContext(s.window)) {
            if (imc == s.boundImm) ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(s.window, imc);
        }
    }
    if (s.ownedImm) {
        if (ImmContext(s.window).handle == s.ownedImm) ImmAssociateContext(s.window, nullptr);
        ImmDestroyContext(std::exchange(s.ownedImm, nullptr));
    }
    s.imm = false;
    if (s.store) {
        if (s.store->composing && s.context) {
            ITfContextOwnerCompositionServices* service = nullptr;
            if (SUCCEEDED(s.context->QueryInterface(__uuidof(ITfContextOwnerCompositionServices),
                                                    reinterpret_cast<void**>(&service)))) {
                service->TerminateComposition(nullptr);
                service->Release();
            }
        }
    }
    if (s.document && s.manager) {
        ITfDocumentMgr* current = nullptr;
        if (SUCCEEDED(s.manager->GetFocus(&current)) && current && sameCom(current, s.document))
            s.manager->SetFocus(s.previous);
        release(current);
    }
    release(s.previous);
    if (s.document) s.document->Pop(TF_POPF_ALL);
    release(s.context);
    release(s.document);
    release(s.store);
}

void locate();

bool attachTsf() {
    if (!s.manager) return false;
    s.store = new (std::nothrow) TextStore(s.window, s.base);
    if (!s.store) return false;
    locate();
    TfEditCookie cookie;
    if (FAILED(s.manager->CreateDocumentMgr(&s.document))) return false;
    auto pluginBase = battle.beforePush(s.window, s.document);
    if (FAILED(s.document->CreateContext(s.client, 0, static_cast<ITextStoreACP*>(s.store), &s.context, &cookie)) ||
        FAILED(s.document->Push(s.context)) || FAILED(s.manager->GetFocus(&s.previous))) return false;
    subscribeCandidates(); // Optional: a host with an existing exclusive sink keeps its own UI.
    return battle.focusPlugin(s.window, s.manager, s.document, s.previous, std::move(pluginBase));
}

bool sameProfile(const TF_INPUTPROCESSORPROFILE& a, const TF_INPUTPROCESSORPROFILE& b) {
    return a.dwProfileType == b.dwProfileType && a.langid == b.langid && a.hkl == b.hkl &&
           a.clsid == b.clsid && a.guidProfile == b.guidProfile;
}

TF_INPUTPROCESSORPROFILE resolveProfile(TF_INPUTPROCESSORPROFILE active, HKL keyboard) {
    const LANGID language = LOWORD(reinterpret_cast<ULONG_PTR>(keyboard));
    if (PRIMARYLANGID(language) != LANG_CHINESE) return {};
    if (active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && active.langid == language &&
        active.clsid != GUID_NULL && active.guidProfile != GUID_NULL &&
        (!active.hklSubstitute || active.hklSubstitute == keyboard || !ImmIsIME(keyboard))) return active;
    if (!ImmIsIME(keyboard)) return {};
    TF_INPUTPROCESSORPROFILE imm{};
    imm.dwProfileType = TF_PROFILETYPE_KEYBOARDLAYOUT;
    imm.langid = language;
    imm.hkl = keyboard;
    return imm;
}

TF_INPUTPROCESSORPROFILE activeProfile(HKL keyboard) {
    TF_INPUTPROCESSORPROFILE active{};
    if (s.profiles && s.profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &active) == S_OK)
        return resolveProfile(active, keyboard);
    const LANGID language = LOWORD(reinterpret_cast<ULONG_PTR>(keyboard));
    if (s.languageProfiles && PRIMARYLANGID(language) == LANG_CHINESE && !ImmIsIME(keyboard)) {
        IEnumTfLanguageProfiles* enumerator = nullptr;
        if (s.languageProfiles->EnumLanguageProfiles(language, &enumerator) == S_OK && enumerator) {
            Com<IEnumTfLanguageProfiles> profiles(enumerator);
            TF_LANGUAGEPROFILE item{};
            ULONG count;
            while (profiles->Next(1, &item, &count) == S_OK) {
                if (!item.fActive || item.catid != GUID_TFCAT_TIP_KEYBOARD) continue;
                active = {};
                active.dwProfileType = TF_PROFILETYPE_INPUTPROCESSOR;
                active.langid = item.langid;
                active.clsid = item.clsid;
                active.guidProfile = item.guidProfile;
                return resolveProfile(active, keyboard);
            }
        }
    }
    return resolveProfile({}, keyboard);
}

// A TIP may share its substitute HKL with unrelated TIPs. Only the exact TIP owns its description.
const std::vector<std::wstring>* namesForProfile(const TF_INPUTPROCESSORPROFILE& active) {
    if (!active.dwProfileType) return nullptr;
    if (sameProfile(s.namedProfile, active)) return &s.profileNames;
    std::vector<std::wstring> names;
    if (active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR) {
        if (s.languageProfiles) {
            BSTR text = nullptr;
            const auto hr = s.languageProfiles->GetLanguageProfileDescription(active.clsid, active.langid, active.guidProfile, &text);
            const std::unique_ptr<wchar_t, decltype(&SysFreeString)> owned(text, SysFreeString);
            const UINT length = SysStringLen(text);
            if (hr == S_OK && length && !std::wmemchr(text, L'\0', length)) names.emplace_back(text, length);
        }
    } else {
        const HKL keyboard = active.hkl;
        for (auto read : {ImmGetDescriptionW, ImmGetIMEFileNameW}) {
            const UINT length = read(keyboard, nullptr, 0);
            if (!length || length > 32767) continue;
            std::wstring name(length + 1, L'\0');
            if (read(keyboard, name.data(), length + 1) != length) continue;
            name.resize(length);
            if (read == ImmGetIMEFileNameW) name.erase(0, name.find_last_of(L"/\\") + 1);
            if (!name.empty()) names.push_back(std::move(name));
        }
    }
    s.profileNames = std::move(names);
    s.namedProfile = active;
    return &s.profileNames;
}

bool attachImm() {
    if ((s.boundImm = ImmContext(s.window).handle)) return true;
    s.ownedImm = ImmCreateContext();
    if (!s.ownedImm) return false;
    const auto previous = ImmAssociateContext(s.window, s.ownedImm);
    if (previous) ImmAssociateContext(s.window, previous);
    s.boundImm = ImmContext(s.window).handle;
    return !previous && s.boundImm == s.ownedImm;
}

void locate() {
    RECT client{};
    if (!GetClientRect(s.window, &client) || client.right <= 0 || client.bottom <= 0) return;
    const auto& r = s.sample.rects;
    POINT a{MulDiv(client.right, r[0], 10000), MulDiv(client.bottom, r[1], 10000)};
    POINT b{MulDiv(client.right, r[2], 10000), MulDiv(client.bottom, r[3], 10000)};
    b.x = std::max(b.x, a.x + 1);
    b.y = std::max(b.y, a.y + 1);
    if (s.imm) {
        if (auto imc = ImmGetContext(s.window)) {
            CANDIDATEFORM form{};
            form.dwStyle = CFS_EXCLUDE;
            form.ptCurrentPos = {a.x, b.y};
            form.rcArea = {a.x, a.y, b.x, b.y};
            ImmSetCandidateWindow(imc, &form);
            COMPOSITIONFORM composition{CFS_POINT, a, {}};
            ImmSetCompositionWindow(imc, &composition);
            ImmReleaseContext(s.window, imc);
        }
    } else if (s.store) {
        POINT first{MulDiv(client.right, r[4], 10000), MulDiv(client.bottom, r[5], 10000)};
        POINT last{MulDiv(client.right, r[6], 10000), MulDiv(client.bottom, r[7], 10000)};
        if (ClientToScreen(s.window, &a) && ClientToScreen(s.window, &b) &&
            ClientToScreen(s.window, &first) && ClientToScreen(s.window, &last)) {
            const RECT caret{a.x, a.y, b.x, b.y};
            s.store->layout(caret, {first.x, first.y, last.x, last.y});
        }
    }
}

bool valid(const Draft& draft) {
    const auto& text = draft.text;
    if (text.size() > TextStore::Capacity || draft.first < 0 || draft.last < draft.first ||
        static_cast<size_t>(draft.last) > text.size()) return false;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned unit = text[i];
        if (!unit || (unit >= 0xdc00 && unit <= 0xdfff)) return false;
        if (unit >= 0xd800 && unit <= 0xdbff) {
            if (++i == text.size() || text[i] < 0xdc00 || text[i] > 0xdfff ||
                i == static_cast<size_t>(draft.first) || i == static_cast<size_t>(draft.last)) return false;
        }
    }
    return true;
}

bool commit(const Draft& after) {
    if (!s.token || !foreground()) return false;
    const auto& before = s.base;
    if (after == before) return true;
    const auto keyboard = GetKeyboardLayout(0);
    if (keyboard != s.keyboard || !sameProfile(activeProfile(keyboard), s.boundProfile)) return false;
    if (!valid(after)) return false;
    if (!s.commit(s.token, before.text.c_str(), before.first, before.last, before.leading,
                  after.text.c_str(), after.first, after.last, after.leading)) return false;
    s.base = after;
    return true;
}

void flushTsf() {
    if (!s.store || s.store->composing) return;
    const auto& after = s.store->draft;
    const auto& old = s.base;
    // An empty result that only removes the pre-composition selection is a cancellation.
    const auto removed = static_cast<size_t>(old.last - old.first);
    const bool restoredEmpty = s.store->finishedComposition && removed &&
        after.text.size() + removed == old.text.size() &&
        after.text.compare(0, old.first, old.text, 0, old.first) == 0 &&
        after.text.compare(old.first, std::wstring::npos, old.text, old.last, std::wstring::npos) == 0;
    const bool toppedOut = s.rollover.key && s.store->finishedComposition && after.text != old.text &&
        after.text == s.rollover.expectedText && after.first == s.rollover.caret && after.last == after.first;
    if (s.store->finishedComposition) clearImmCandidates();
    s.store->finishedComposition = false;
    if (s.store->cancelled || restoredEmpty) {
        s.store->cancelled = false;
        s.store->updateDraft(old);
    } else if (!commit(after)) {
        detach();
    } else if (toppedOut && s.rollover.key && s.base.text == s.rollover.expectedText) {
        s.rollover.committed = true;
    }
}

bool refreshSnapshot() {
    s.sample.token = 0;
    if (s.pending == State::Transition::None && foreground()) s.refresh();
    return s.pending == State::Transition::None && s.sample.token && foreground();
}

void syncAttachment(HKL keyboard, const TF_INPUTPROCESSORPROFILE& active) {
    if (!active.dwProfileType) { detach(); s.attachFailed = false; return; }
    const bool imm = active.dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT;
    const bool draftChanged = s.token == s.sample.token && !(s.base == s.sample.draft);
    if (s.token && (s.token != s.sample.token || s.keyboard != keyboard || s.imm != imm ||
                    !sameProfile(active, s.boundProfile) || (imm && ImmContext(s.window).handle != s.boundImm) ||
                    (draftChanged && (s.immComposing || (s.store && s.store->composing))))) detach();
    if (!s.token) {
        s.base = s.sample.draft;
        s.keyboard = keyboard;
        s.imm = imm;
        s.token = s.sample.token;
        s.boundProfile = active;
        if (!(imm ? attachImm() : attachTsf())) {
            s.attachFailed = true;
            detach();
            return;
        }
        s.attachFailed = false;
        if (imm) DefWindowProcW(s.window, WM_IME_SETCONTEXT, TRUE, ISC_SHOWUIALL & ~ISC_SHOWUICOMPOSITIONWINDOW);
    } else if (draftChanged) {
        s.rollover = {};
        s.image = {};
        s.base = s.sample.draft;
        if (s.store) s.store->updateDraft(s.base);
    }
    locate();
}

void syncAttachment() {
    const auto keyboard = GetKeyboardLayout(0);
    syncAttachment(keyboard, activeProfile(keyboard));
}

void sync() {
    if (refreshSnapshot()) syncAttachment();
    else detach();
}

void handleKey(MSG& msg) {
    const bool down = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN;
    const bool up = msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP;
    if (!up && !down) return;
    if (msg.hwnd != s.window || !foreground()) {
        return;
    }
    // Check chat focus before consulting the IME or consuming a paired key-up.
    flushTsf();
    sync();
    if (!s.token) return;
    s.image = {};
    const auto originalKey = msg.wParam;
    const auto key = originalKey == VK_PROCESSKEY ? ImmGetVirtualKey(s.window) : originalKey;
    const bool tracked = key < ImeKeyCount;
    if (tracked && down && !(msg.lParam & (1L << 30))) s.swallowed[key] = false;
    const bool follow = tracked && s.swallowed[key];
    if (tracked && up) s.swallowed[key] = false;

    bool eaten = false;
    if (s.store && s.keys) {
        const bool wasComposing = s.store->composing;
        BOOL wants = FALSE, handled = FALSE;
        const HRESULT test = down ? s.keys->TestKeyDown(msg.wParam, msg.lParam, &wants)
                                  : s.keys->TestKeyUp(msg.wParam, msg.lParam, &wants);
        if (test == S_OK && wants) {
            const HRESULT result = down ? s.keys->KeyDown(msg.wParam, msg.lParam, &handled)
                                        : s.keys->KeyUp(msg.wParam, msg.lParam, &handled);
            eaten = result == S_OK && handled;
        }
        if (down && key == VK_RETURN && wasComposing) eaten = true;
        if (down && key == VK_ESCAPE && wasComposing) {
            s.store->cancelled = true;
            if (s.store->composing) detach();
            eaten = true;
        }
        flushTsf();
    } else if (s.imm && originalKey == VK_PROCESSKEY) {
        // TranslateMessage still needs PROCESSKEY to produce IMM messages.
        if (down && tracked) s.swallowed[key] = true;
        if (down && key == VK_ESCAPE && s.immComposing) {
            detach();
            eaten = true;
        } else return;
    } else if (s.imm && down && key == VK_ESCAPE && s.immComposing) {
        detach();
        eaten = true;
    }
    if (down && eaten && tracked) s.swallowed[key] = true;
    if (eaten || follow) {
        msg.message = WM_NULL;
        msg.wParam = 0;
        msg.lParam = 0;
    }
}

void handleQueuedIme(MSG& msg);

LRESULT CALLBACK getMessage(int code, WPARAM kind, LPARAM param) {
    if (code == HC_ACTION && kind == PM_REMOVE && !s.busy && !grantingLock()) {
        Busy busy;
        auto& message = *reinterpret_cast<MSG*>(param);
        try {
            if (s.pending == State::Transition::None) {
                handleQueuedIme(message);
                handleKey(message);
            }
        } catch (...) { detach(); }
    }
    return CallNextHookEx(nullptr, code, kind, param);
}

void clearImmCandidates() {
    s.immCandidates = CandidatePage{};
    s.immListMask = 0;
}

DWORD handleImmCandidates(WPARAM notification, DWORD mask) {
    const ImmContext imc(s.window);
    if (!imc.handle || imc.handle != s.boundImm) {
        clearImmCandidates();
        return mask;
    }
    if (notification == IMN_CLOSECANDIDATE) {
        const DWORD suppressed = mask & s.immListMask;
        if (suppressed) clearImmCandidates();
        return mask & ~suppressed;
    }
    if (!foreground() || s.readingImm) return mask;
    // Only intercept OPEN while a page can be drawn. A list opened natively keeps its CHANGE/CLOSE.
    if (!s.immListMask && notification != IMN_OPENCANDIDATE) return mask;
    if (s.immListMask && !(mask & s.immListMask)) return mask;
    struct Reading {
        Reading() { s.readingImm = true; }
        ~Reading() { s.readingImm = false; }
    } reading;
    const auto attachment = s.attachment;
    const DWORD wanted = s.immListMask ? s.immListMask : mask;
    for (DWORD index = 0; index < 32; ++index) {
        const DWORD bit = DWORD{1} << index;
        if (!(wanted & bit)) continue;
        const DWORD bytes = ImmGetCandidateListW(imc.handle, index, nullptr, 0);
        if (bytes < sizeof(CANDIDATELIST) || bytes > MaxCandidateBytes) continue;
        std::vector<DWORD> buffer((bytes + sizeof(DWORD) - 1) / sizeof(DWORD));
        const DWORD copied = ImmGetCandidateListW(imc.handle, index,
            reinterpret_cast<CANDIDATELIST*>(buffer.data()), bytes);
        CandidatePage page;
        if (copied > bytes || !readImmPage(buffer.data(), copied, page)) continue;
        if (!s.token || s.attachment != attachment || !foreground() ||
            ImmContext(s.window).handle != imc.handle) return mask;
        s.immCandidates = std::move(page);
        s.immListMask = bit;
        return mask & ~bit;
    }
    if (s.attachment == attachment) {
        const DWORD reopen = s.immListMask;
        clearImmCandidates();
        // The host never saw OPEN for this list. Deliver it before forwarding CHANGE.
        if (reopen && notification == IMN_CHANGECANDIDATE)
            SendMessageW(s.window, WM_IME_NOTIFY, IMN_OPENCANDIDATE, reopen);
    }
    return mask;
}

void captureImmResult() {
    const auto attachment = s.attachment;
    const ImmContext imc(s.window);
    const auto text = immText(imc.handle, GCS_RESULTSTR);
    if (text.empty() || s.attachment != attachment || !s.imm || !s.token) return;
    auto& pending = s.pendingImm;
    if (pending.text.empty() || !(pending.before == s.base)) pending = {attachment, s.base, {}};
    const auto kept = s.base.text.size() - (s.base.last - s.base.first);
    if (kept + pending.text.size() + text.size() <= TextStore::Capacity) pending.text += text;
}

bool ImeGameplay();
void WINAPI ImeStop();

Busy::~Busy() {
    if (!previous && s.pending == State::Transition::None && !s.pendingImm.text.empty()) {
        try {
            auto pending = std::move(s.pendingImm);
            s.pendingImm = {};
            const auto keyboard = GetKeyboardLayout(0);
            if (keyboard == s.keyboard && activeProfile(keyboard).dwProfileType == TF_PROFILETYPE_KEYBOARDLAYOUT && s.imm &&
                pending.attachment == s.attachment && s.token && s.sample.token == s.token &&
                pending.before == s.base && pending.before == s.sample.draft && foreground()) {
                auto& next = pending.before;
                next.text.replace(next.first, next.last - next.first, pending.text);
                next.first += static_cast<LONG>(pending.text.size());
                next.last = next.first;
                next.leading = false;
                if (!commit(next)) detach();
                // Any synchronous result during commit was based on the pre-commit selection.
                s.pendingImm = {};
            }
        } catch (...) { detach(); }
    }
    s.busy = previous;
    if (!previous && !grantingLock()) {
        const auto next = std::exchange(s.pending, State::Transition::None);
        if (next == State::Transition::Stop) ImeStop();
        else if (next == State::Transition::Gameplay) ImeGameplay();
        else if (next == State::Transition::Detach) { Busy busy; detach(); }
    }
}

DWORD filterCandidateNotification(WPARAM notification, DWORD mask) {
    switch (notification) {
    case IMN_OPENCANDIDATE:
    case IMN_CHANGECANDIDATE:
    case IMN_CLOSECANDIDATE:
        break;
    default: return mask;
    }
    if (!s.imm || !s.token || !foreground()) return mask;
    try { return handleImmCandidates(notification, mask); }
    catch (...) { clearImmCandidates(); return mask; }
}

bool ownsImeMessage(bool nested) {
    // A synchronous message during as_snapshot must not re-enter Flash or use the old token.
    if (nested) return s.pending == State::Transition::None && s.token && s.sample.token == s.token && foreground();
    if (refreshSnapshot() && s.sample.token == s.token) return true;
    detach();
    return false;
}

bool handleComposition(UINT message, LPARAM flags, bool nested) {
    if (nested && !ownsImeMessage(true)) return false;
    const auto lifecycle = s.immLifecycle;
    if (s.imm && message == WM_IME_COMPOSITION && (flags & GCS_RESULTSTR) && foreground() &&
        (!nested || s.base == s.sample.draft)) captureImmResult();
    if (!nested && !ownsImeMessage(false)) return false;
    if (message == WM_IME_ENDCOMPOSITION ||
        (message == WM_IME_COMPOSITION && (flags & GCS_RESULTSTR) && !(flags & GCS_COMPSTR)))
        clearImmCandidates();
    if (!s.imm) return true;
    if (!nested) {
        const auto attachment = s.attachment;
        syncAttachment();
        if (!s.imm || (message != WM_IME_STARTCOMPOSITION && attachment != s.attachment)) return s.token != 0;
    }
    if (lifecycle == s.immLifecycle && (message == WM_IME_STARTCOMPOSITION || message == WM_IME_ENDCOMPOSITION)) {
        s.immComposing = message == WM_IME_STARTCOMPOSITION;
        ++s.immLifecycle;
    }
    return true;
}

bool routedImeMessage(UINT message, WPARAM w) {
    switch (message) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        return w == VK_PROCESSKEY;
    case WM_IME_STARTCOMPOSITION: case WM_IME_COMPOSITION: case WM_IME_ENDCOMPOSITION:
    case WM_IME_CHAR: case WM_IME_NOTIFY: case WM_IME_SETCONTEXT:
        return true;
    default: return false;
    }
}

void handleQueuedIme(MSG& msg) {
    if (msg.hwnd != s.window || !s.token) return;
    switch (msg.message) {
    case WM_IME_NOTIFY: {
        if (!ownsImeMessage(false)) return;
        const auto original = static_cast<DWORD>(msg.lParam);
        const auto remaining = filterCandidateNotification(msg.wParam, original);
        if (remaining == original) return;
        if (remaining) { msg.lParam = remaining; return; }
        break;
    }
    case WM_IME_STARTCOMPOSITION: case WM_IME_COMPOSITION: case WM_IME_ENDCOMPOSITION:
        if (!handleComposition(msg.message, msg.lParam, false)) return;
        break;
    case WM_IME_CHAR:
        if (!ownsImeMessage(false)) return;
        break;
    default:
        return;
    }
    // Scaleform may preprocess retrieved IME messages before dispatch reaches wndProc.
    msg.message = WM_NULL;
    msg.wParam = 0;
    msg.lParam = 0;
}

LRESULT CALLBACK wndProc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (message == WM_NCDESTROY) {
        battle.windowDestroyed(window);
        if (s.busy || grantingLock()) deferTransition(State::Transition::Detach);
        else { Busy busy; detach(); }
        RemoveWindowSubclass(window, wndProc, id);
        s.window = nullptr;
    } else if (message == WM_KILLFOCUS || message == WM_INPUTLANGCHANGE) {
        if (s.busy || grantingLock()) deferTransition(State::Transition::Detach);
        else { Busy busy; detach(); }
    } else if (s.token && !grantingLock() && s.pending == State::Transition::None && routedImeMessage(message, w)) {
        const bool nested = s.busy;
        Busy busy;
        try {
            if (message == WM_IME_STARTCOMPOSITION || message == WM_IME_COMPOSITION || message == WM_IME_ENDCOMPOSITION) {
                if (handleComposition(message, l, nested)) return 0;
            } else if (ownsImeMessage(nested)) {
                switch (message) {
                case WM_IME_SETCONTEXT: {
                    const DWORD hidden = (s.immListMask & ISC_SHOWUIALLCANDIDATEWINDOW) |
                                         (s.imm ? ISC_SHOWUICOMPOSITIONWINDOW : 0);
                    l &= ~static_cast<LPARAM>(hidden);
                    break;
                }
                case WM_IME_NOTIFY: {
                    const DWORD mask = filterCandidateNotification(w, static_cast<DWORD>(l));
                    if (mask != static_cast<DWORD>(l)) {
                        if (!mask) return 0;
                        l = mask;
                    }
                    break; // Deliver input-mode changes and remaining lists to the host.
                }
                default: return 0; // VK_PROCESSKEY or WM_IME_CHAR; TSF and GCS_RESULTSTR own text.
                }
            }
        } catch (...) { detach(); }
    }
    return DefSubclassProc(window, message, w, l);
}

void stop() {
    if (s.hook) UnhookWindowsHookEx(s.hook);
    s.hook = nullptr;
    detach();
    if (s.window) RemoveWindowSubclass(s.window, wndProc, SubclassId);
    release(s.keys);
    release(s.profiles);
    release(s.languageProfiles);
    if (s.activated) s.manager->Deactivate();
    release(s.manager);
    if (s.coInitialized) CoUninitialize();
    const bool busy = s.busy;
    const auto pending = s.pending;
    s = State{};
    s.busy = busy;
    s.pending = pending;
}

void initialize(HWND window) {
    s.thread = GetCurrentThreadId();
    s.window = window;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    s.coInitialized = SUCCEEDED(co);
    if (s.coInitialized || co == RPC_E_CHANGED_MODE) {
        CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITfThreadMgr),
                         reinterpret_cast<void**>(&s.manager));
        s.activated = s.manager && SUCCEEDED(s.manager->Activate(&s.client));
        if (s.activated)
            s.manager->QueryInterface(__uuidof(ITfKeystrokeMgr), reinterpret_cast<void**>(&s.keys));
        if (!s.keys) {
            if (s.activated) s.manager->Deactivate();
            s.activated = false;
            release(s.manager);
        }
        CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                         IID_PPV_ARGS(&s.languageProfiles));
        if (s.languageProfiles) s.languageProfiles->QueryInterface(IID_PPV_ARGS(&s.profiles));
    }
}

bool ImeGameplay() {
    if (s.busy || grantingLock()) {
        deferTransition(State::Transition::Gameplay);
        return false;
    }
    Busy busy;
    if (s.thread) stop();
    // Status 5 is bookkeeping only. The host owns the thread and window input state.
    s.gameplayActive = true;
    return true;
}

int ImeStart(Refresh refresh, Commit commitCallback) {
    if (s.busy || grantingLock()) return 0;
    const HWND window = gameWindow();
    if (s.hook && s.window && (!window || window == s.window)) return 1;
    Busy busy;
    if (s.thread) stop();
    battle.beginChat();
    s.gameplayActive = false;
    if (!window || !refresh || !commitCallback) return 0;
    initialize(window);
    s.refresh = refresh;
    s.commit = commitCallback;
    if (!SetWindowSubclass(window, wndProc, SubclassId, 0) ||
        !(s.hook = SetWindowsHookExW(WH_GETMESSAGE, getMessage, nullptr, s.thread))) {
        stop();
        return 0;
    }
    return 1;
}

void WINAPI ImeStop() {
    if (s.busy || grantingLock()) {
        deferTransition(State::Transition::Stop);
        return;
    }
    if (!s.thread) { s.gameplayActive = false; return; }
    Busy busy;
    stop();
}

void restoreWubiPage();

void ImeTick() {
    if (s.busy || grantingLock() || !s.hook) return;
    Busy busy;
    if (s.pending != State::Transition::None) return;
    try {
        flushTsf();
        sync();
        sampleCandidateUI();
        restoreWubiPage();
    } catch (...) { detach(); }
}

bool imageSession() {
    return s.store && s.token && s.token == s.sample.token && s.pending == State::Transition::None &&
           s.candidates.labels.empty() && sogouWubi() && s.keyboard == GetKeyboardLayout(0) &&
           sameProfile(activeProfile(s.keyboard), s.boundProfile) && focusedDocument();
}

// Deliver a complete key pair directly to the current TIP, without queueing game input.
bool privateTsfKey(WPARAM key) {
    const LPARAM down = 1 | (MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_VSC) << 16);
    BOOL wants = FALSE, handled = FALSE;
    if (s.keys->TestKeyDown(key, down, &wants) != S_OK || !wants ||
        s.keys->KeyDown(key, down, &handled) != S_OK || !handled) return false;
    const LPARAM up = down | LPARAM(0xc0000000u);
    if (s.keys->TestKeyUp(key, up, &wants) == S_OK && wants) s.keys->KeyUp(key, up, &handled);
    return true;
}

void restoreWubiPage() {
    if (!s.rollover.key || !s.rollover.released) return;
    const auto pending = std::exchange(s.rollover, {});
    if (!pending.committed || !s.keys || !s.uiSink || s.uiSink->hasElements() || !imageSession() || !uiLess() ||
        modifiedKey() || s.store->composing || !(s.store->draft == s.base) || s.base.text != pending.expectedText ||
        s.base.first != pending.caret || s.base.last != pending.caret || sogouCandidatePopup()) return;
    const auto attachment = s.attachment;
    if (privateTsfKey(VK_ESCAPE) && s.attachment == attachment && imageSession() && !s.store->composing &&
        s.store->draft == s.base && privateTsfKey(pending.key)) sampleCandidateUI();
}

// Q5 onward can have no public page even though the TIP is painting the new candidates.
[[maybe_unused]] const CandidateImage* candidateImage() {
    if (s.busy || grantingLock()) return nullptr;
    Busy busy;
    RECT size{};
    HWND window = imageSession() ? sogouCandidatePopup() : nullptr;
    if (!window || !GetClientRect(window, &size) || !candidateImageSize(size.right, size.bottom)) {
        s.image = {};
        return nullptr;
    }
    if (window != s.image.source || size.right != s.image.width || size.bottom != s.image.height) {
        const auto attachment = s.attachment;
        auto next = printCandidatePopup(window, size.right, size.bottom);
        // PrintWindow dispatches synchronously and the owner can close or transfer focus inside it.
        RECT after{};
        if (s.attachment != attachment || !imageSession() || sogouCandidatePopup() != window ||
            !GetClientRect(window, &after) || !EqualRect(&after, &size)) next = {};
        s.image = std::move(next);
    }
    return s.image.argb.empty() ? nullptr : &s.image;
}

int WINAPI ImeStatus() {
    if (s.gameplayActive) return 5;
    if (!s.hook || !s.window) return 0;
    if (s.token) return s.imm ? 3 : 2;
    return s.attachFailed && s.sample.token ? 4 : 1;
}

void updateSnapshot(unsigned token, const wchar_t* text, size_t length,
                    int first, int last, bool leading, const int* rects) {
    s.sample.token = 0;
    if (!token || first < 0 || last < first || static_cast<size_t>(last) > length) return;
    for (int i = 0; i < 8; ++i) if (rects[i] < 0 || rects[i] > 10000) return;
    if (rects[0] > rects[2] || rects[1] >= rects[3] || rects[4] >= rects[6] || rects[5] >= rects[7]) return;
    try {
        const bool atStart = first != last && leading;
        const auto& prior = s.sample.draft;
        if (prior.first != first || prior.last != last || prior.leading != atStart ||
            prior.text.compare(0, prior.text.size(), text, length) != 0) {
            Draft draft{std::wstring(text, length), first, last, atStart};
            if (!valid(draft)) return;
            s.sample.draft = std::move(draft);
        }
        std::copy_n(rects, 8, s.sample.rects.begin());
        s.sample.token = token;
    } catch (...) { }
}

#ifdef TEST_IME_ROUTING
}
#else
thread_local PyObject* pyRefresh = nullptr;
thread_local PyObject* pyCommit = nullptr;

// Window callbacks can run outside a Python call, or during a nested Python call.
struct PythonCallback {
    PyGILState_STATE gil = PyGILState_Ensure();
    PyObject *type, *value, *trace;
    PythonCallback() { PyErr_Fetch(&type, &value, &trace); }
    ~PythonCallback() {
        PyErr_Restore(type, value, trace);
        PyGILState_Release(gil);
    }
};

void WINAPI refreshPython() {
    if (!pyRefresh || !Py_IsInitialized()) return;
    PythonCallback lock;
    PyObject* callback = pyRefresh;
    Py_INCREF(callback);
    PyObject* result = PyObject_CallObject(callback, nullptr);
    if (!result) PyErr_WriteUnraisable(callback);
    Py_XDECREF(result);
    Py_DECREF(callback);
}

int WINAPI commitPython(unsigned token, const wchar_t* before, int first, int last, int leading,
                        const wchar_t* after, int newFirst, int newLast, int newLeading) {
    if (!pyCommit || !Py_IsInitialized()) return 0;
    PythonCallback lock;
    PyObject* callback = pyCommit;
    Py_INCREF(callback);
    char format[] = "(Iuiiiuiii)";
    PyObject* result = PyObject_CallFunction(callback, format, token, before, first, last,
                                             leading, after, newFirst, newLast, newLeading);
    int accepted = result ? PyObject_IsTrue(result) : -1;
    if (accepted < 0) PyErr_WriteUnraisable(callback);
    Py_XDECREF(result);
    Py_DECREF(callback);
    return accepted > 0;
}

PyObject* startPython(PyObject*, PyObject* args) {
    PyObject *refresh, *commit;
    if (!PyArg_ParseTuple(args, "OO:ImeStart", &refresh, &commit)) return nullptr;
    if (!PyCallable_Check(refresh) || !PyCallable_Check(commit)) {
        PyErr_SetString(PyExc_TypeError, "ImeStart requires two callbacks");
        return nullptr;
    }
    const int attached = ImeStart(refreshPython, commitPython);
    if (attached && (refresh != pyRefresh || commit != pyCommit)) {
        Py_INCREF(refresh);
        Py_INCREF(commit);
        Py_XDECREF(pyRefresh);
        Py_XDECREF(pyCommit);
        pyRefresh = refresh;
        pyCommit = commit;
    }
    return PyBool_FromLong(attached);
}

PyObject* stopPython(PyObject*, PyObject*) {
    ImeStop();
    Py_CLEAR(pyRefresh);
    Py_CLEAR(pyCommit);
    Py_RETURN_NONE;
}

PyObject* tickPython(PyObject*, PyObject*) {
    ImeTick();
    Py_RETURN_NONE;
}

PyObject* candidatesPython(PyObject*, PyObject*) {
    const auto& page = s.candidates;
    PyObject* labels = PyList_New(page.labels.size());
    if (!labels) return nullptr;
    for (size_t i = 0; i < page.labels.size(); ++i) {
        const auto& text = page.labels[i];
        PyObject* label = PyUnicode_FromUnicode(text.data(), text.size());
        if (!label) { Py_DECREF(labels); return nullptr; }
        PyList_SET_ITEM(labels, i, label);
    }
    return Py_BuildValue("(iNu#)", page.selection, labels,
                         page.preedit.c_str(), static_cast<Py_ssize_t>(page.preedit.size()));
}

PyObject* imagePython(PyObject*, PyObject*) {
    try {
        const auto* image = candidateImage();
        if (!image || image->argb.empty()) Py_RETURN_NONE;
        return Py_BuildValue("(iis#)", static_cast<int>(image->width), static_cast<int>(image->height),
                             reinterpret_cast<const char*>(image->argb.data()), static_cast<Py_ssize_t>(image->argb.size()));
    } catch (const std::bad_alloc&) { return PyErr_NoMemory(); }
}

PyObject* profilePython(PyObject*, PyObject*) {
    if (!s.thread) Py_RETURN_NONE;
    try {
        const auto active = activeProfile(GetKeyboardLayout(0));
        const auto* names = namesForProfile(active);
        if (!names) Py_RETURN_NONE;
        PyObject* result = PyTuple_New(names->size());
        if (!result) return nullptr;
        for (size_t i = 0; i < names->size(); ++i) {
            const auto& text = (*names)[i];
            PyObject* name = PyUnicode_FromUnicode(text.data(), text.size());
            if (!name) { Py_DECREF(result); return nullptr; }
            PyTuple_SET_ITEM(result, i, name);
        }
        return Py_BuildValue("(sN)", active.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR ? "tsf" : "imm", result);
    } catch (const std::bad_alloc&) { return PyErr_NoMemory(); }
}

PyObject* statusPython(PyObject*, PyObject*) { return PyInt_FromLong(ImeStatus()); }

PyObject* battleBaselinePython(PyObject*, PyObject*) { return PyBool_FromLong(ImeBattleBaseline()); }
PyObject* battleHandoffPython(PyObject*, PyObject*) { return PyString_FromString(ImeBattleHandoff()); }
PyObject* battleEndPython(PyObject*, PyObject*) { ImeBattleEnd(); Py_RETURN_NONE; }

PyObject* gameplayPython(PyObject*, PyObject*) {
    const bool stopped = ImeGameplay();
    Py_CLEAR(pyRefresh);
    Py_CLEAR(pyCommit);
    return PyBool_FromLong(stopped);
}

PyObject* clearPython(PyObject*, PyObject*) {
    s.sample.token = 0;
    Py_RETURN_NONE;
}

PyObject* snapshotPython(PyObject*, PyObject* args) {
    unsigned token;
    const Py_UNICODE* text;
    Py_ssize_t length;
    int first, last, leading, r[8];
    if (!PyArg_ParseTuple(args, "Iu#iii(iiiiiiii):ImeSnapshot", &token, &text, &length, &first, &last,
                          &leading, &r[0], &r[1], &r[2], &r[3], &r[4], &r[5], &r[6], &r[7])) return nullptr;
    if (length > TextStore::Capacity || std::wmemchr(text, L'\0', length)) {
        PyErr_SetString(PyExc_ValueError, "Invalid UTF-16 snapshot");
        return nullptr;
    }
    updateSnapshot(token, text, static_cast<size_t>(length), first, last, leading != 0, r);
    Py_RETURN_NONE;
}

PyMethodDef methods[] = {
    {"ImeStart", startPython, METH_VARARGS, nullptr},
    {"ImeStop", stopPython, METH_NOARGS, nullptr},
    {"ImeTick", tickPython, METH_NOARGS, nullptr},
    {"ImeCandidateImage", imagePython, METH_NOARGS, nullptr},
    {"ImeCandidates", candidatesPython, METH_NOARGS, nullptr},
    {"ImeProfile", profilePython, METH_NOARGS, nullptr},
    {"ImeStatus", statusPython, METH_NOARGS, nullptr},
    {"ImeGameplay", gameplayPython, METH_NOARGS, nullptr},
    {"ImeBattleBaseline", battleBaselinePython, METH_NOARGS, nullptr},
    {"ImeBattleHandoff", battleHandoffPython, METH_NOARGS, nullptr},
    {"ImeBattleEnd", battleEndPython, METH_NOARGS, nullptr},
    {"ImeClear", clearPython, METH_NOARGS, nullptr},
    {"ImeSnapshot", snapshotPython, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};
}

PyMODINIT_FUNC init_wot_native_ime() { Py_InitModule("_wot_native_ime", methods); }
#endif
#endif
