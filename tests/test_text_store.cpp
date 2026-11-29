#define NOMINMAX
#include "TextStore.h"
#include "CandidateList.h"
#include <cassert>
#include <cstdio>
#include <functional>

std::wstring testPreedit(const Draft&, TextStore*);
ITfUIElementMgr* startCandidateTest(HWND, ITfThreadMgr*, ITfDocumentMgr*, ITfContext*, TextStore*, ITfUIElementSink*&);
bool sampledPageIs(const std::vector<std::wstring>&, int selection = -1);
void endCandidateTest();
bool testImmCandidatePage(const void*, DWORD, bool);
bool testImmPreview();

struct Candidate final : ITfCandidateListUIElement {
    ITfDocumentMgr* document;
    ULONG refs = 1;
    bool shown = false;
    bool readable = true;
    bool ownerUnavailable = false;
    unsigned showCalls = 0;
    bool countedTerminator = false;
    bool interiorNull = false;
    bool exposesPages = true;
    HRESULT sizeQuery = S_OK;
    HRESULT filledResult = S_OK;
    bool omitLastOffset = false;
    bool globalStarts = false;
    UINT currentPage = 1;
    std::function<void()> onShow;
    explicit Candidate(ITfDocumentMgr* owner) : document(owner) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        *out = nullptr;
        if (iid != IID_IUnknown && iid != __uuidof(ITfUIElement) && iid != candidateListId) return E_NOINTERFACE;
        *out = static_cast<ITfCandidateListUIElement*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    HRESULT STDMETHODCALLTYPE GetDescription(BSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetGUID(GUID* guid) override { *guid = candidateListId; return S_OK; }
    HRESULT STDMETHODCALLTYPE Show(BOOL show) override {
        ++showCalls;
        shown = show != FALSE;
        if (onShow) onShow();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE IsShown(BOOL* show) override { *show = shown; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetUpdatedFlags(DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** owner) override {
        if (ownerUnavailable && !readable) { *owner = nullptr; return E_FAIL; }
        if (!document) { *owner = nullptr; return E_NOTIMPL; }
        document->AddRef();
        *owner = document;
        return S_OK;
    }
    UINT count = 4;
    HRESULT STDMETHODCALLTYPE GetCount(UINT* out) override { *out = count; return S_OK; }
    HRESULT selectionResult = S_OK;
    HRESULT STDMETHODCALLTYPE GetSelection(UINT* index) override { *index = 3; return selectionResult; }
    HRESULT STDMETHODCALLTYPE GetString(UINT index, BSTR* value) override {
        const wchar_t* rows[] = {L"first", L"second", L"\u6d4b", L"\u8bd5"};
        if (!readable) return E_FAIL;
        if (index >= 4) return E_INVALIDARG;
        if (interiorNull) *value = SysAllocStringLen(L"a\0b", 3);
        else *value = SysAllocStringLen(rows[index], static_cast<UINT>(std::wcslen(rows[index])) + countedTerminator);
        return *value ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE GetPageIndex(UINT* offsets, UINT size, UINT* count) override {
        if (!exposesPages) return E_NOTIMPL;
        *count = 2;
        if (offsets) {
            if (size < 2) return E_INVALIDARG;
            offsets[0] = 0;
            if (!omitLastOffset) offsets[1] = globalStarts ? 4 : 2;
        }
        return offsets && !(sizeQuery == S_FALSE && size == *count) ? filledResult : sizeQuery;
    }
    HRESULT STDMETHODCALLTYPE SetPageIndex(UINT*, UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCurrentPage(UINT* page) override { *page = currentPage; return S_OK; }
};

#include "test_sink_alias.h"

int main() {
    _set_error_mode(_OUT_TO_STDERR);
    {
        TextStore store(nullptr, {});
        SinkAlias first, alias, foreign;
        alias.identity = &first;
        assert(store.AdviseSink(__uuidof(ITextStoreACPSink), &first, 0) == S_OK);
        assert(store.AdviseSink(__uuidof(ITextStoreACPSink), &alias, 0) == S_OK);
        assert(store.AdviseSink(__uuidof(ITextStoreACPSink), &foreign, 0) == CONNECT_E_ADVISELIMIT);
        assert(store.UnadviseSink(&foreign) == CONNECT_E_NOCONNECTION);
        assert(store.UnadviseSink(&first) == S_OK);
        assert(first.refs == 1 && foreign.refs == 1);
    }
    {
        SinkAlias first, next;
        TextStore store(nullptr, {});
        constexpr DWORD notifications = TS_AS_TEXT_CHANGE | TS_AS_SEL_CHANGE;
        const auto switchView = [&] {
            assert(store.UnadviseSink(&first) == S_OK);
            assert(store.AdviseSink(__uuidof(ITextStoreACPSink), &next, notifications) == S_OK);
        };
        assert(store.AdviseSink(__uuidof(ITextStoreACPSink), &first, notifications) == S_OK);
        first.onGrant = [&] {
            HRESULT nested = E_FAIL;
            assert(store.RequestLock(TS_LF_READWRITE, &nested) == S_OK && nested == TS_S_ASYNC);
            switchView();
        };
        HRESULT granted = E_FAIL;
        assert(store.RequestLock(TS_LF_READ, &granted) == S_OK && granted == S_OK);
        assert(first.grants == 1 && next.grants == 0);
        assert(store.UnadviseSink(&next) == S_OK);
        assert(store.AdviseSink(__uuidof(ITextStoreACPSink), &first, notifications) == S_OK);
        first.onText = switchView;
        store.updateDraft({L"edited", 6, 6, false});
        assert(next.selections == 0 && first.refs == 1);
        assert(store.UnadviseSink(&next) == S_OK && next.refs == 1);
    }
    // CANDIDATELIST with three UTF-16 entries and a second page starting at index 1.
    DWORD imm[] = {48, 0, 3, 2, 1, 2, 36, 40, 44, 'a', 0x4f60, 0x597d};
    assert(testImmCandidatePage(imm, sizeof imm, true));
    assert(testImmCandidatePage(imm, sizeof imm - 1, false));
    imm[8] = 46;
    imm[11] = 0x597d597d;
    assert(testImmCandidatePage(imm, sizeof imm, false));
    DWORD largePage[6 + 17 + 17] = {sizeof largePage, 0, 17, 16, 0, 17};
    for (DWORD i = 0; i < 17; ++i) {
        largePage[6 + i] = (6 + 17 + i) * sizeof(DWORD);
        largePage[6 + 17 + i] = 0x4f60;
    }
    if (!testImmCandidatePage(largePage, sizeof largePage, false)) {
        std::fputs("IMM accepted a partial candidate page\n", stderr);
        return 1;
    }
    DWORD code[] = {32, IME_CAND_CODE, 1, 0, 0, 1, 28, 0x4f60}; // dwOffset is a character in this format.
    assert(testImmCandidatePage(code, sizeof code, false));
    assert(testImmPreview());

    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    ITfThreadMgr* manager = nullptr;
    assert(SUCCEEDED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                     __uuidof(ITfThreadMgr), reinterpret_cast<void**>(&manager))));
    TfClientId id = 0;
    assert(manager->Activate(&id) == S_OK); // Same activation as the host process.
    ITfDocumentMgr* document = nullptr;
    assert(SUCCEEDED(manager->CreateDocumentMgr(&document)));
    auto* store = new TextStore(nullptr, {L"abc", 1, 2, false});
    ITfContext* context = nullptr;
    TfEditCookie cookie = 0;
    assert(SUCCEEDED(document->CreateContext(id, 0, static_cast<ITextStoreACP*>(store), &context, &cookie)));
    assert(SUCCEEDED(document->Push(context)));
    LONG end = 0;
    assert(store->GetEndACP(&end) == TS_E_NOLOCK);
    LONG first = 0, last = 0;
    assert(store->QueryInsert(1, 2, 2, &first, &last) == S_OK && first == 1 && last == 2);
    assert(store->QueryInsert(3, 3, 2, &first, &last) == S_OK && first == 3 && last == 3);
    assert(store->QueryInsert(2, 4, 1, &first, &last) == TS_E_INVALIDPOS);

    // Run an actual TSF edit session so the store's selection, write lock and
    // replacement are exercised by the same COM context used by the mod.
    struct Insert final : ITfEditSession, ITfCompositionSink {
        ITfContext* ctx;
        TextStore* store;
        ITfComposition* composition = nullptr;
        Insert(ITfContext* context, TextStore* textStore) : ctx(context), store(textStore) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
            if (iid == __uuidof(IUnknown) || iid == __uuidof(ITfEditSession)) *out = static_cast<ITfEditSession*>(this);
            else if (iid == __uuidof(ITfCompositionSink)) *out = static_cast<ITfCompositionSink*>(this);
            else { *out = nullptr; return E_NOINTERFACE; }
            AddRef();
            return S_OK;
        }
        ULONG refs = 1;
        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
        ULONG STDMETHODCALLTYPE Release() override { return --refs; }
        HRESULT STDMETHODCALLTYPE OnCompositionTerminated(TfEditCookie, ITfComposition*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie token) override {
            if (store->finishedComposition && !composition) {
                LONG end = 0, first = -1, last = -1;
                assert(store->GetEndACP(&end) == S_OK);
                TS_SELECTION_ACP atEnd{end, end, {TS_AE_END, FALSE}};
                assert(store->SetSelection(1, &atEnd) == S_OK);
                assert(store->InsertTextAtSelection(TS_IAS_QUERYONLY, L"xy", 2, &first, &last, nullptr) == S_OK);
                assert(first == end && last == end);
                TS_TEXTCHANGE change{};
                assert(store->InsertTextAtSelection(0, L"xy", 2, &first, &last, &change) == S_OK);
                assert(first == end && last == end + 2);
                assert(change.acpStart == end && change.acpOldEnd == end && change.acpNewEnd == last);
                return S_OK;
            }
            if (composition) {
                ITfRange* range = nullptr;
                HRESULT result = composition->GetRange(&range);
                if (SUCCEEDED(result)) {
                    result = range->SetText(token, 0, L"\u4f60\u597d", 2);
                    range->Release();
                }
                if (SUCCEEDED(result)) result = composition->EndComposition(token);
                composition->Release();
                composition = nullptr;
                return result;
            }
            ITfInsertAtSelection* insertion = nullptr;
            HRESULT result = ctx->QueryInterface(__uuidof(ITfInsertAtSelection), reinterpret_cast<void**>(&insertion));
            if (FAILED(result)) return result;
            ITfRange* range = nullptr;
            result = insertion->InsertTextAtSelection(token, 0, L"nihao", 5, &range);
            insertion->Release();
            if (FAILED(result)) {
                std::fprintf(stderr, "TSF insertion: 0x%08lx\n", static_cast<unsigned long>(result));
                return result;
            }
            ITfContextComposition* owner = nullptr;
            result = ctx->QueryInterface(__uuidof(ITfContextComposition), reinterpret_cast<void**>(&owner));
            if (SUCCEEDED(result)) {
                result = owner->StartComposition(token, range, this, &composition);
                if (FAILED(result)) std::fprintf(stderr, "TSF StartComposition: 0x%08lx\n", static_cast<unsigned long>(result));
                if (SUCCEEDED(result)) assert(composition && store->composing);
                owner->Release();
            }
            range->Release();
            return result;
        }
    } insert(context, store);
    HRESULT outcome = E_FAIL;
    assert(SUCCEEDED(context->RequestEditSession(id, &insert, TF_ES_SYNC | TF_ES_READWRITE, &outcome)));
    if (FAILED(outcome)) std::fprintf(stderr, "TSF edit session result: 0x%08lx\n", static_cast<unsigned long>(outcome));
    assert(SUCCEEDED(outcome));
    assert(testPreedit({L"abc", 1, 2, false}, store) == L"nihao");
    assert(SUCCEEDED(context->RequestEditSession(id, &insert, TF_ES_SYNC | TF_ES_READWRITE, &outcome)));
    assert(SUCCEEDED(outcome));
    assert(testPreedit({L"abc", 1, 2, false}, store).empty());
    assert(store->draft.text == L"a\u4f60\u597dc" && store->draft.first == 3 && store->draft.last == 3);
    assert(!store->composing && store->finishedComposition);
    assert(SUCCEEDED(context->RequestEditSession(id, &insert, TF_ES_SYNC | TF_ES_READWRITE, &outcome)));
    assert(SUCCEEDED(outcome));
    assert(store->draft.text == L"a\u4f60\u597dcxy" && store->draft.first == 6 && store->draft.last == 6);

    // The test candidate lives in a separate translation unit from the mod's COM client.
    ITfDocumentMgr* other = nullptr;
    assert(manager->CreateDocumentMgr(&other) == S_OK);
    Candidate candidate(document), foreign(other);
    foreign.shown = true;
    const std::vector<std::wstring> secondPage{L"\u6d4b", L"\u8bd5"};
    ITfUIElementSink* sink = nullptr;
    HWND window = CreateWindowW(L"STATIC", L"Wubi candidate test", WS_POPUP | WS_VISIBLE,
                                0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    assert(window);
    SetForegroundWindow(window);
    SetFocus(window);
    assert(gameWindow() == window);
    Com<ITfUIElementMgr> ui(startCandidateTest(window, manager, document, context, store, sink));
    assert(ui);
    BOOL show = TRUE;
    DWORD ownId, foreignId;
    Candidate paging(document);
    paging.sizeQuery = S_FALSE; // A zero-capacity query can still report the required size.
    assert(ui->BeginUIElement(&paging, &show, &ownId) == S_OK && !show && sampledPageIs(secondPage, 1));
    assert(ui->EndUIElement(ownId) == S_OK);
    paging.sizeQuery = S_OK;
    paging.filledResult = S_FALSE;
    assert(ui->BeginUIElement(&paging, &show, &ownId) == S_OK && !show && sampledPageIs(secondPage, 1));
    assert(ui->EndUIElement(ownId) == S_OK);
    paging.omitLastOffset = true;
    assert(ui->BeginUIElement(&paging, &show, &ownId) == S_OK && show && sampledPageIs({}));
    assert(ui->EndUIElement(ownId) == S_OK);
    paging.omitLastOffset = false;
    paging.filledResult = S_OK;
    paging.globalStarts = true;
    paging.currentPage = 0;
    assert(ui->BeginUIElement(&paging, &show, &ownId) == S_OK && !show &&
           sampledPageIs({L"first", L"second", L"\u6d4b", L"\u8bd5"}, 3));
    assert(ui->EndUIElement(ownId) == S_OK);
    paging.currentPage = 1; // This page's global indices lie outside the exposed rows.
    assert(ui->BeginUIElement(&paging, &show, &ownId) == S_OK && show && sampledPageIs({}));
    assert(ui->EndUIElement(ownId) == S_OK);
    // A TIP may expose valid rows but return E_NOTIMPL for the owning document.
    Candidate anonymous(nullptr);
    const auto expectFallback = [&](bool owned) {
        assert(ui->BeginUIElement(&anonymous, &show, &ownId) == S_OK && !show == owned);
        if (owned) assert(sampledPageIs(secondPage, 1)); else assert(sampledPageIs({}));
        assert(ui->EndUIElement(ownId) == S_OK);
    };
    assert(manager->SetFocus(document) == S_OK);
    store->composing = false;
    expectFallback(false);
    store->composing = true;
    expectFallback(true);
    SetFocus(nullptr);
    expectFallback(false);
    SetFocus(window);
    assert(manager->SetFocus(other) == S_OK);
    expectFallback(false);
    assert(manager->SetFocus(document) == S_OK);
    ITfContext* temporary = nullptr;
    assert(document->CreateContext(id, 0, nullptr, &temporary, &cookie) == S_OK);
    assert(document->Push(temporary) == S_OK);
    expectFallback(false);
    assert(document->Pop(0) == S_OK);
    temporary->Release();
    expectFallback(true);
    assert(ui->BeginUIElement(&foreign, &show, &foreignId) == S_OK && show && sampledPageIs({}));
    for (int scenario : {0, 1, 2}) {
        candidate.countedTerminator = scenario == 1; // Bingling 13.9 counts the trailing UTF-16 NUL.
        const bool initiallyShown = scenario != 0;
        candidate.shown = initiallyShown;
        candidate.ownerUnavailable = scenario == 2;
        candidate.readable = true;
        store->composing = true;
        assert(ui->BeginUIElement(&candidate, &show, &ownId) == S_OK && !show);
        assert(sampledPageIs(secondPage, 1));
        store->composing = false;
        assert(sampledPageIs(secondPage, 1));
        candidate.readable = false;
        assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs({}));
        assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs({})); // Invalid code can span multiple keys.
        candidate.readable = true;
        assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs(secondPage, 1));
        assert(ui->EndUIElement(ownId) == S_OK && sampledPageIs({}));
        candidate.readable = false;
        assert(ui->BeginUIElement(&candidate, &show, &ownId) == S_OK && show);
        assert(ui->EndUIElement(ownId) == S_OK && sampledPageIs({}));
        assert(candidate.shown == initiallyShown && !candidate.showCalls && candidate.refs == 1);
    }
    assert(ui->EndUIElement(foreignId) == S_OK && foreign.shown && !foreign.showCalls && foreign.refs == 1);

    candidate.readable = true;
    candidate.interiorNull = true;
    assert(ui->BeginUIElement(&candidate, &show, &ownId) == S_OK && show && sampledPageIs({}));
    assert(ui->EndUIElement(ownId) == S_OK);
    candidate.interiorNull = false;
    candidate.count = 0;
    assert(ui->BeginUIElement(&candidate, &show, &ownId) == S_OK && !show && sampledPageIs({}));
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs({}) && candidate.showCalls == 0);
    candidate.count = 4; // Metasequoia publishes an empty update before the first filled page.
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs(secondPage, 1));
    candidate.selectionResult = S_FALSE;
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs(secondPage));
    candidate.selectionResult = S_OK;
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs(secondPage, 1));
    // A second, unpublished list keeps its window without hiding an owned page.
    Candidate unpublished(document);
    unpublished.exposesPages = false;
    DWORD nativeId;
    assert(ui->BeginUIElement(&unpublished, &show, &nativeId) == S_OK && show);
    assert(sampledPageIs(secondPage, 1));
    assert(ui->EndUIElement(nativeId) == S_OK && !unpublished.showCalls);
    // Invalid page boundaries on an owned list relinquish it exactly once, even if data later returns.
    candidate.shown = false;
    candidate.exposesPages = false;
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs({}) && candidate.shown && candidate.showCalls == 1);
    candidate.exposesPages = true;
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs({}) && candidate.showCalls == 1);
    assert(ui->EndUIElement(ownId) == S_OK && sampledPageIs({}));
    candidate.count = 0;
    candidate.shown = false;
    assert(ui->BeginUIElement(&candidate, &show, &ownId) == S_OK && !show);
    candidate.count = 4;
    candidate.exposesPages = false; // Force a genuine read failure during a pending page.
    candidate.onShow = [&] { assert(sink->EndUIElement(ownId) == S_OK); };
    assert(ui->UpdateUIElement(ownId) == S_OK && sampledPageIs({}) && candidate.showCalls == 2);
    candidate.count = 4;
    assert(sink->UpdateUIElement(ownId) == S_OK && sampledPageIs({}));
    assert(ui->EndUIElement(ownId) == S_OK);
    endCandidateTest();
    ui.reset();
    DestroyWindow(window);
    other->Release();

    document->Pop(TF_POPF_ALL);
    context->Release();
    document->Release();
    store->Release();
    manager->Deactivate();
    manager->Release();
    CoUninitialize();
    std::puts("TSF document, selection replacement, composition lifecycle and candidate UI passed");
}
