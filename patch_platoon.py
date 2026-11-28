"""Patch the verified CN platoon bundle in memory for packaging."""
import hashlib
import io
import os

CHAT_PATH = 'gui/gameface/_dist/production/lobby/platoon/subViews/Chat/Chat.js'


def patch_chat(original_bytes):
    if hashlib.sha256(original_bytes).hexdigest() != '5105c2dd62d0376fe6ffea68834f9f47cfaaa77b82e4e524a6db8cd0c71f634a':
        raise ValueError('unrecognized platoon Chat.js; recheck component and model bindings')
    source = original_bytes.decode('utf-8')
    with io.open(os.path.join(os.path.dirname(__file__), 'platoon_chat.js'), encoding='utf-8') as src:
        helper = src.read()
    changes = (
        ('(()=>{var __webpack_modules__', '(()=>{' + helper + '\nvar __webpack_modules__'),
        ('const b=(0,l.useCallback)(()=>{f.current', '''const ime=(0,l.useRef)(null);
        (0,l.useLayoutEffect)(()=>{const bridge=mountPlatoonIme(f.current,g,e.externalModel);ime.current=bridge;return()=>{ime.current=null;bridge.dispose()}},[e.externalModel]);
        const b=(0,l.useCallback)(()=>{f.current'''),
        ('u(p),b()', 'u(f.current?f.current.value:p),b()'),
        ('"Enter"===e.key&&A()', '"Enter"===e.key&&ime.current&&ime.current.sendEnter(e.nativeEvent)&&A()'),
    )
    for anchor, replacement in changes:
        if source.count(anchor) != 1:
            raise ValueError('platoon patch anchor mismatch: ' + anchor)
        source = source.replace(anchor, replacement)
    return source.encode('utf-8')
