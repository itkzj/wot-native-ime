// Injected inside the shipped Chat.js closure. The component owns the input and its draft setter.
function mountPlatoonIme(field, setDraft, model) {
    let command, observer, session = '', rev = 0, lastId = 0, previous, timer;
    let composing = false, suppressEnterUp = false, fieldFocused = document.activeElement === field, pageOpen = false, ruler;
    let route = null;
    const remove = [];
    function on(node, name, handler) {
        node.addEventListener(name, handler);
        remove.push(() => node.removeEventListener(name, handler));
    }
    function write(event) { command({data: JSON.stringify(event)}); }
    function close() {
        const old = session;
        session = ''; previous = null;
        clearInterval(timer); pageOpen=false; route=null;
        if (old) write({type:'blur', session:old});
    }
    function focused() {
        return fieldFocused && viewEnv.getShowingStatus() <= 1 && !document.hidden && !composing;
    }
    function rects(start, end, leading) {
        const r = field.getBoundingClientRect(), pos = viewEnv.getViewGlobalPositionRem();
        const view = viewEnv.getViewSizePx(), client = viewEnv.getClientSizePx();
        if (!(r.width > 0 && r.height > 0 && innerWidth > 0 && innerHeight > 0 && view.width > 0 && view.height > 0 && client.width > 0 && client.height > 0)) return null;
        if (!ruler) {
            ruler = document.createElement('span');
            ruler.style.cssText = 'position:fixed;visibility:hidden;white-space:pre;pointer-events:none;';
            document.body.appendChild(ruler);
        }
        const css = getComputedStyle(field);
        ruler.style.fontFamily = css.fontFamily; ruler.style.fontSize = css.fontSize;
        ruler.style.fontWeight = css.fontWeight; ruler.style.letterSpacing = css.letterSpacing;
        const prefix = field.value.slice(0, leading ? start : end);
        if (ruler.textContent !== prefix) ruler.textContent = prefix;
        const caret = Math.max(r.left, Math.min(r.right - 1, r.left + field.clientLeft + (parseFloat(css.paddingLeft)||0) + ruler.getBoundingClientRect().width - (field.scrollLeft||0)));
        const norm = n => Math.round(Math.min(10000,Math.max(0,n*10000)));
        const x = n => norm((viewEnv.remToPx(pos.x) + n*view.width/innerWidth)/client.width);
        const y = n => norm((viewEnv.remToPx(pos.y) + n*view.height/innerHeight)/client.height);
        const result = [x(caret),y(r.top),x(caret+1),y(r.bottom),x(r.left),y(r.top),x(r.right),y(r.bottom)];
        return result.every(Number.isFinite) && result[6]>result[4] && result[7]>result[5] ? result : null;
    }
    function read() {
        const text=field.value, start=field.selectionStart, end=field.selectionEnd, leading=start!==end && field.selectionDirection==='backward';
        if (!Number.isInteger(start) || !Number.isInteger(end)) return null;
        const boxes=rects(start,end,leading);
        return boxes && {text,start,end,leading,route,maxLength:field.maxLength,rects:boxes};
    }
    let lastDraftRev = 0, draft;
    function sameDraft(a,b) {
        return a && b && a.text===b.text && a.start===b.start && a.end===b.end && a.leading===b.leading;
    }
    function publish(snapshot, extra) {
        if (!previous || !sameDraft(snapshot,draft)) lastDraftRev=rev+1;
        draft=snapshot;
        previous=JSON.stringify(snapshot);
        write(Object.assign({type:'snapshot',session,rev:++rev},snapshot,extra));
    }
    let applying = false;
    function sync() {
        if (applying) return;
        if (!command || !focused()) {
            if (session) close();
            return;
        }
        const s=read(); if (!s) return close();
        if (!session) {
            mountPlatoonIme.sequence=Math.max((mountPlatoonIme.sequence||0)+1, Date.now()*1000);
            session=String(mountPlatoonIme.sequence);
            rev=lastId=0; timer=setInterval(sync,150);
        }
        if (JSON.stringify(s)!==previous) {
            if (!sameDraft(s,draft)) pageOpen=false;
            publish(s);
        }
    }
    function receive(raw) {
        let state; try { state=JSON.parse(raw); } catch (_) { return; }
        if (!session || !state || state.session!==session || !focused()) return;
        const nextRoute = state.route==='bridge' || state.route==='stock' ? state.route : null;
        if (route!==nextRoute) {
            pageOpen=false; route=nextRoute; sync();
        }
        if (route!=='bridge') return;
        const c=state.commit;
        if (c && Number.isSafeInteger(c.id) && c.id>lastId) {
            const snapshot=read(); if (!snapshot) return close();
            lastId=c.id;
            let ok=Number.isSafeInteger(c.rev) && lastDraftRev<=c.rev && c.rev<=rev && sameDraft(snapshot,c.before) && sameDraft(snapshot,draft) && typeof c.text==='string' && c.text.length<=field.maxLength && Number.isInteger(c.start) && Number.isInteger(c.end) && c.start>=0 && c.start<=c.end && c.end<=c.text.length;
            if (ok) {
                applying=true;
                try {
                    field.value=c.text;
                    const matchesSelection=()=>field.selectionStart===c.start && field.selectionEnd===c.end &&
                        (c.start===c.end || (field.selectionDirection==='backward')===c.leading);
                    if (!matchesSelection()) field.setSelectionRange(c.start,c.end,c.leading?'backward':'forward');
                    if (field.value!==c.text || !matchesSelection()) throw Error('Field rejected IME draft');
                    setDraft(field.value);
                } catch (_) {
                    ok=false; field.value=snapshot.text;
                    try { field.setSelectionRange(snapshot.start,snapshot.end,snapshot.leading?'backward':'forward'); } catch (_) {}
                    setDraft(snapshot.text);
                } finally { applying=false; }
            }
            pageOpen=false;
            const current=read();
            if (!current || !focused()) return close();
            publish(current,{type:'ack',id:c.id,ok});
        }
        const page=state.candidates;
        if (!page || page.rev===rev) pageOpen=Boolean(page && (page.private || page.composition || page.items.length));
    }
    on(field,'keydown', e=>{
        if (e.key==='Enter' || e.code==='Enter' || e.code==='NumpadEnter' || e.keyCode===13)
            suppressEnterUp=Boolean((e.repeat && suppressEnterUp) || e.isComposing || e.keyCode===229 || composing || pageOpen);
    });
    on(field,'compositionstart',()=>{composing=true;close()});
    on(field,'compositionend',()=>{composing=false;sync()});
    const blur=()=>{fieldFocused=false;composing=false;close()};
    on(field,'blur',blur); on(field,'focusout',blur);
    // Optional extension: stock models have neither member. Ordinary chat still uses the original handlers.
    try {
        command=model.readByPath('onWotImeInput');
        if (typeof command==='function' && typeof model.readByPath('wotImeState')==='string') {
            // Gameface publishes primitive changes on their owning model.
            let previousState;
            observer=model.subscribe(root=>{
                if (!root || root.wotImeState===previousState) return;
                previousState=root.wotImeState;
                receive(previousState);
            });
            const focus=()=>{fieldFocused=true;sync()};
            on(field,'focus',focus); on(field,'focusin',focus);
            on(field,'input',sync); on(field,'select',sync);
            on(document,'selectionchange',sync);
            on(document,'visibilitychange',sync); on(window,'resize',sync);
            for (const name of ['self.onShowingStatusChanged','clientResized','self.onScaleUpdated']) {
                engine.on(name,sync); remove.push(()=>engine.off(name,sync));
            }
            sync();
        } else command=null;
    } catch (_) { command=null; }
    return {
        sendEnter(e) {
            const send=!suppressEnterUp && !e.isComposing && e.keyCode!==229 && !composing && !pageOpen;
            suppressEnterUp=false;
            return send;
        },
        dispose() {close();remove.forEach(fn=>fn());if(observer!=null)model.unsubscribe(observer,R.views.lobby.platoon.subViews.Chat('resId'));if(ruler&&ruler.parentNode)ruler.parentNode.removeChild(ruler);}
    };
}
