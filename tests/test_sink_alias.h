#pragma once
#include "TextStore.h"
#include <functional>

// Two sink interfaces may have different addresses while sharing one IUnknown.
struct SinkAlias final : ITextStoreACPSink {
    SinkAlias* identity = this;
    ULONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == IID_IUnknown) *out = static_cast<IUnknown*>(identity);
        else if (iid == __uuidof(ITextStoreACPSink)) *out = static_cast<ITextStoreACPSink*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++identity->refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --identity->refs; }
    std::function<void()> onText, onGrant;
    unsigned selections = 0, grants = 0;
    HRESULT STDMETHODCALLTYPE OnTextChange(DWORD, const TS_TEXTCHANGE*) override { if (onText) onText(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSelectionChange() override { ++selections; return S_OK; }
    HRESULT STDMETHODCALLTYPE OnLayoutChange(TsLayoutCode, TsViewCookie) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnStatusChange(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnAttrsChange(LONG, LONG, ULONG, const TS_ATTRID*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnLockGranted(DWORD) override { ++grants; if (onGrant) onGrant(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnStartEditTransaction() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnEndEditTransaction() override { return S_OK; }
};
