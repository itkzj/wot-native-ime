# -*- coding: utf-8 -*-
"""Run using Windows Python 2.7, optionally pass the stock scripts.pkg path."""
from contextlib import contextmanager
import json
import marshal
import sys
import types
import zipfile
import wot_native_ime_platoon as bridge


class Event(list):
    def __iadd__(self, callback):
        self.append(callback)
        return self

    def __isub__(self, callback):
        self.remove(callback)
        return self


class ViewModel(object):
    def __init__(self, properties, commands):
        self.properties, self.commands = [], []
        self._initialize()
        assert (len(self.properties), len(self.commands)) == (properties, commands)

    def _initialize(self):
        pass

    def _addStringProperty(self, name, value):
        self.properties.append(name)

    _addArrayProperty = _addViewModelProperty = _addBoolProperty = _addStringProperty

    def _addCommand(self, name):
        self.commands.append(name)
        return Event()

    @contextmanager
    def transaction(self):
        self.hold()
        yield self
        self.commit()

    def hold(self):
        self.pending = None

    def commit(self):
        self.state = self.pending

    def rollback(self):
        self.pending = None

    def _setString(self, index, value):
        assert self.properties[index] == 'wotImeState'
        self.pending = json.loads(value)


class BaseModel(ViewModel):
    def _initialize(self):
        self.properties.extend(('headerExtraInfo', 'messages', 'canClearInput'))
        self.onSend = self._addCommand('onSend')
        self.onInputCleared = self._addCommand('onInputCleared')


def from_client(path):
    with zipfile.ZipFile(path) as package:
        def stock(relative):
            module = marshal.loads(package.read('scripts/client/gui/impl/' + relative + '.pyc')[8:])
            return next(item for item in module.co_consts if isinstance(item, types.CodeType))
        chat = stock('gen/view_models/views/lobby/platoon/chat_model')
        view = stock('lobby/platoon/view/subview/platoon_chat_subview')
        methods = dict((m.co_name, m) for m in view.co_consts if isinstance(m, types.CodeType))
        assert view.co_name == 'ChatSubview' and 'ChatModel' in methods['__init__'].co_names
        for lifecycle, listeners in (('_initialize', '__addListeners'), ('_finalize', '__removeListeners')):
            assert '_ChatSubview' + listeners in methods[lifecycle].co_names
            assert set(('onSend', 'onInputCleared')) <= set(methods[listeners].co_names)
        assert 'message' in methods['__onSend'].co_consts and 'sendMessage' in methods['__onSend'].co_names
        string_prop = stock('gen/view_models/views/lobby/platoon/chat_message_part_model')
        assert any(isinstance(m, types.CodeType) and '_setString' in m.co_names for m in string_prop.co_consts)
        scope = dict(__name__='client_test', __builtins__=__builtins__, Array=list, ChatMessagePartModel=object, ChatMessageModel=object)
        scope['ChatModel'] = type('ChatModel', (ViewModel,), types.FunctionType(chat, scope)())
        assert 'transaction' in methods['__onInputCleared'].co_names
        wulf = marshal.loads(package.read('scripts/client/frameworks/wulf/view/view_model.pyc')[8:])
        view_model = next(c for c in wulf.co_consts if isinstance(c, types.CodeType) and c.co_name == 'ViewModel')
        txn = next(c for c in view_model.co_consts if isinstance(c, types.CodeType) and c.co_name == 'transaction')
        scope['ChatModel'].transaction = contextmanager(types.FunctionType(txn, scope))
        return scope['ChatModel']


def run(pkg=None):
    subview = types.ModuleType('platoon_chat_subview')
    prefix = ''
    for part in 'gui.impl.lobby.platoon.view.subview'.split('.'):
        prefix = (prefix + '.' + part).lstrip('.')
        owner = sys.modules[prefix] = types.ModuleType(prefix)
        owner.__path__ = []
    owner.platoon_chat_subview = subview
    original = subview.ChatModel = from_client(pkg) if pkg else BaseModel

    class ChatSubview(object):
        def __init__(self):
            self.viewModel = subview.ChatModel()

        def _initialize(self):
            self.viewModel.onSend += self._stock

        def _finalize(self):
            self.viewModel.onSend -= self._stock

        def _stock(self, payload):
            return payload['message']

    subview.ChatSubview = ChatSubview
    orig_init = ChatSubview.__dict__['_initialize']
    changes = []
    callback = lambda: changes.append(bridge.active())
    bridge.install(callback)
    bridge.install(callback)
    view = ChatSubview()
    view._initialize()
    model = view.viewModel
    assert model.properties == ['headerExtraInfo', 'messages', 'canClearInput', 'wotImeState']
    assert model.commands == ['onSend', 'onInputCleared', 'onWotImeInput']
    assert model.onSend[0]({'message': 'stock draft'}) == 'stock draft'
    receive, = model.onWotImeInput

    def send(kind='snapshot', session='10', rev=1, text=u'', **changes):
        msg = dict(type=kind, session=session, rev=rev, route='bridge', text=text, start=len(text), end=len(text),
                   leading=False, maxLength=255, rects=[2, 3, 2, 5, 1, 2, 5, 7])
        msg.update(changes)
        receive({'data': json.dumps(msg)})

    def retry_publication(action, *args):
        old_state = model.state
        def fail(index, value):
            raise RuntimeError('model write failed')
        model._setString = fail
        try:
            action(*args)
        except RuntimeError as exc:
            assert str(exc) == 'model write failed'
        else:
            raise AssertionError('expected a failed model write')
        finally:
            del model._setString
        assert model.state is old_state
        action(*args)
        delivered = model.state
        assert delivered is not old_state
        action(*args)
        assert model.state is delivered

    receive({'data': '{'})
    send(rects=[1] * 8)
    send(start=True)
    assert not changes
    send()
    adapter = bridge.active()
    token = adapter.generation
    retry_publication(adapter.set_route, 'bridge')
    assert model.state['route'] == 'bridge'
    assert adapter.as_snapshot() is None
    send(rev=2, rects=[2, 1, 2, 3, 1, 1, 5, 3])
    assert adapter.as_snapshot()[5:] == (2, 1, 2, 3, 1, 1, 5, 3)
    assert adapter.flashObject is adapter and len(adapter.as_snapshot()) == 13
    assert adapter.as_commit(token, u'', 0, 0, False, u'甲', 1, 1, False)
    first = model.state['commit']
    retry_publication(adapter.as_candidates, token, -1, [], u'aaaa')
    assert model.state['candidates']['composition'] == u'aaaa'
    assert 'preedit-only' in adapter.stages and 'candidates' not in adapter.stages
    adapter.as_candidates(token, 0, [u'乙'], u'')
    assert 'candidates' in adapter.stages
    assert model.state['commit'] == first and model.state['candidates']['items'] == [u'乙']
    send(rev=3)  # Pre-ack snapshot of the old DOM text must not roll back optimistic edits.
    assert adapter.as_snapshot()[1:5] == (u'甲', 1, 1, False)
    assert adapter.as_commit(token, u'甲', 1, 1, False, u'甲乙', 2, 2, False)
    assert adapter.as_commit(token, u'甲乙', 2, 2, False, u'甲乙丙', 1, 3, True)
    assert model.state['commit'] == first
    send('ack', rev=4, text=u'甲', id=first['id'], ok=True)
    second = model.state['commit']
    assert second == dict(text=u'甲乙丙', start=1, end=3, leading=True, rev=4, id=first['id']+1,
                          before=dict(text=u'甲', start=1, end=1, leading=False))
    send('ack', rev=5, text=u'甲', id=first['id'], ok=True)
    assert model.state['commit'] == second
    send('ack', rev=6, text=u'甲乙丙', start=1, end=3, leading=True, id=second['id'], ok=True)
    assert model.state['commit'] is None
    # The next page can arrive before the chat field acknowledges an auto-commit.
    assert model.state['candidates'] == dict(rev=6, items=[u'乙'], selected=0, composition=u'')
    adapter.as_candidates(token, -1, [], u'zzx')
    assert model.state['candidates']['composition'] == u'zzx' and not model.state['candidates']['items']
    adapter.as_candidates(token, -1, [], u'')
    assert model.state['candidates'] is None and bridge.active() is adapter
    adapter.as_candidates(token, 0, [u'乙'], u'q')
    assert model.state['candidates'] == dict(rev=6, items=[u'乙'], selected=0, composition=u'q')
    send(rev=5, text=u'旧')
    assert adapter.as_snapshot()[1:5] == (u'甲乙丙', 1, 3, True)
    assert not adapter.as_commit(token, u'甲乙丙', 1, 3, False, u'X', 1, 1, False)
    assert not adapter.as_commit(token, u'甲乙丙', 1, 3, True, u'\U0001f600', 1, 1, False)
    assert adapter.as_commit(token, u'甲乙丙', 1, 3, True, u'好', 1, 1, False)
    send('ack', rev=7, text=u'用户更改', id=model.state['commit']['id'], ok=False)
    assert adapter.as_snapshot()[1] == u'用户更改' and model.state['commit'] is None
    adapter.set_route('stock')
    assert model.state == dict(session='10', route='stock', commit=None, candidates=None)
    adapter.set_route(None)
    assert model.state == dict(session='10', route=None, commit=None, candidates=None)
    assert changes == [adapter]
    send(session='11')
    assert bridge.active() is adapter and adapter.generation != token
    send('blur')
    send(text=u'旧')
    assert adapter.client[0] == u''
    send('blur', '11')
    send(session='11')
    assert bridge.active() is None and model.state == dict(session=None, route=None, candidates=None, commit=None)
    send('blur', '12')  # Earlier arrival than the first snapshot of this closed field.
    send(session='12')
    assert bridge.active() is None
    send(session='13')
    view._finalize()
    assert bridge.active() is None and not model.onSend and not model.onWotImeInput
    send(session='14')
    assert bridge.active() is None
    view = ChatSubview()
    view._initialize()
    bridge.uninstall()
    bridge.uninstall()
    assert not view.viewModel.onWotImeInput and subview.ChatModel is original
    assert ChatSubview.__dict__['_initialize'] is orig_init
    print('platoon model, lifecycle, optimistic commits and stale packets: OK')


if __name__ == '__main__':
    run(sys.argv[1] if len(sys.argv) > 1 else None)
