# -*- coding: utf-8 -*-
"""Gameface bridge scoped to the stock platoon chat subview."""
import json

_active = None
_hooks = []
_adapters = {}
_on_change = None


def active():
    return _active


def _integer(value):
    return type(value) in (int, long)


def _valid_draft(text, start, end, leading, limit):
    if not isinstance(text, unicode) or not _integer(start) or not _integer(end) or type(leading) is not bool:
        return False
    # Windows client Python and DOM selection offsets both count UTF-16 units.
    return (0 <= start <= end <= len(text) <= limit and u'\0' not in text and (not leading or start != end) and
            all(i == len(text) or not 0xdc00 <= ord(text[i]) <= 0xdfff for i in (start, end)))


class _Adapter(object):
    def __init__(self, model):
        self.model = model
        self.session = None
        self.last_session = self.generation = self.command_id = 0
        self.publish_pending = False
        self.reset()

    @property
    def flashObject(self):
        return self

    def reset(self):
        global _active
        if _active is self:
            _active = None
        was_focused = self.session is not None
        self.session = self.draft = self.client = self.commit = self.candidates = None
        self.route = self.client_route = None
        self.rev = 0
        self.stages = set()
        if was_focused:
            self.publish()

    def stage(self, name):
        if name not in self.stages:
            self.stages.add(name)
            print('[WotNativeIme] platoon stage=%s session=%s' % (name, self.session))

    def set_route(self, route):
        if self.route != route:
            self.route, self.client_route = route, None
            self.draft = self.client
            self.candidates = self.commit = None
        elif not self.publish_pending:
            return
        self.publish()

    def publish(self):
        state = dict(session=self.session, commit=self.commit, candidates=self.candidates, route=self.route)
        self.publish_pending = False
        try:
            with self.model.transaction() as model:
                model._setString(3, json.dumps(state, separators=(',', ':')))
        except Exception:
            self.publish_pending = True
            raise
        if state['commit']:
            self.stage('commit')
        if state['candidates']:
            self.stage('candidates' if state['candidates']['items'] else 'preedit-only')

    def receive(self, *args, **kwargs):
        global _active
        if not args or self.model is None:
            return
        try:
            payload = args[0]['data']
            if not isinstance(payload, basestring) or len(payload) > 16384:
                return
            msg = json.loads(payload)
            session, kind = msg['session'], msg['type']
            if not isinstance(session, basestring) or not 0 < len(session) <= 20 or not all('0' <= c <= '9' for c in session):
                return
            if kind == 'blur':
                if int(session) >= self.last_session:
                    self.last_session = int(session)
                    if self.session is not None:
                        self.reset()
                        _on_change()
                return
            if kind not in ('ack', 'snapshot'):
                return
            if msg.get('route') not in (None, 'stock', 'bridge'):
                return
            rev, limit = msg['rev'], msg['maxLength']
            draft = tuple(msg[k] for k in ('text', 'start', 'end', 'leading'))
            rects = msg['rects']
            if (not _integer(rev) or rev <= 0 or not _integer(limit) or not 0 < limit <= 255 or
                    not _valid_draft(*(draft + (limit,))) or not isinstance(rects, list) or len(rects) != 8 or
                    not all(_integer(n) and 0 <= n <= 10000 for n in rects) or
                    rects[0] > rects[2] or rects[1] > rects[3] or rects[4] >= rects[6] or rects[5] >= rects[7]):
                return
            if kind == 'ack' and (session != self.session or not self.commit or not _integer(msg['id']) or
                                  msg['id'] != self.commit['id'] or type(msg['ok']) is not bool or rev <= self.commit['rev']):
                return
        except (KeyError, TypeError, ValueError, RuntimeError, IndexError):
            return
        focus = self.session != session
        if focus:
            if kind != 'snapshot' or int(session) <= self.last_session:
                return
            if _active is not None:
                _active.reset()
            self.session = session
            self.last_session = int(session)
            self.generation = self.generation % 4294967295 + 1
            _active = self
            self.stage('snapshot')
        if rev > self.rev:
            self.client_route = msg.get('route')
            self.client, self.rects, self.limit, self.rev = draft, tuple(rects), limit, rev
        elif kind != 'ack':
            return
        if kind == 'ack':
            sent = tuple(self.commit[k] for k in ('text', 'start', 'end', 'leading'))
            self.commit = None
            self.stage('ack-ok' if msg['ok'] and self.client == sent else 'ack-rejected')
            if not msg['ok'] or self.client != sent:
                self.draft = self.client
                self.candidates = None
            elif self.draft != sent:
                self.queue_commit()
        elif self.commit is None:
            self.draft = self.client
        if self.candidates is not None:
            self.candidates['rev'] = self.rev
        if focus:
            _on_change()
            if self.route is None:
                self.publish()
        elif kind == 'ack' or self.candidates is not None:
            self.publish()

    def as_snapshot(self):
        # Require confirmation that this focused component accepted the bridge route.
        if self.session is not None and self.route == self.client_route == 'bridge':
            return (self.generation,) + self.draft + self.rects

    def queue_commit(self):
        self.command_id += 1
        text, start, end, leading = self.draft
        before = dict(zip(('text', 'start', 'end', 'leading'), self.client))
        self.commit = dict(id=self.command_id, rev=self.rev, before=before,
                           text=text, start=start, end=end, leading=leading)

    def as_commit(self, token, before, first, last, leading, after, new_first, new_last, new_leading):
        result = (after, new_first, new_last, new_leading)
        if (self.session is None or token != self.generation or (before, first, last, leading) != self.draft or
                not _valid_draft(*(result + (self.limit,)))):
            return False
        self.draft = result
        if self.commit is None:
            self.queue_commit()
            try:
                self.publish()
            except Exception:
                self.commit = None
                self.draft = self.client
                raise
        return True

    def as_candidates(self, token, selected, items, composition, private=False):
        if self.session is None or token not in (0, self.generation):
            return
        page = None
        if token and (items or composition or private) and len(items) <= 16 and len(composition) <= 8192:
            page = dict(rev=self.rev, items=list(items), selected=selected, composition=composition)
            if private:
                page['private'] = True
        if page != self.candidates or self.publish_pending:
            self.candidates = page
            self.publish()


def _detach(view):
    adapter = _adapters.pop(view, None)
    if adapter is not None:
        adapter.model.onWotImeInput -= adapter.receive
        focused = adapter is _active
        adapter.reset()
        adapter.model = None
        if focused and _on_change:
            _on_change()


def install(on_change):
    global _on_change
    _on_change = on_change
    if _hooks:
        return
    from gui.impl.lobby.platoon.view.subview import platoon_chat_subview as subview
    base = subview.ChatModel

    class ImeChatModel(base):
        __slots__ = ('onWotImeInput',)

        def __init__(self):
            base.__init__(self, properties=4, commands=3)

        def _initialize(self):
            base._initialize(self)
            self._addStringProperty('wotImeState', '')
            self.onWotImeInput = self._addCommand('onWotImeInput')

    view = subview.ChatSubview
    init = view.__dict__['_initialize']
    finish = view.__dict__['_finalize']

    def initialize(instance):
        result = init(instance)
        model = instance.viewModel
        if _hooks and isinstance(model, ImeChatModel) and instance not in _adapters:
            adapter = _Adapter(model)
            model.onWotImeInput += adapter.receive
            _adapters[instance] = adapter
        return result

    def finalize(instance):
        try:
            _detach(instance)
        finally:
            finish(instance)

    for owner, name, replacement in ((subview, 'ChatModel', ImeChatModel), (view, '_initialize', initialize),
                                      (view, '_finalize', finalize)):
        _hooks.append((owner, name, owner.__dict__[name], replacement))
        setattr(owner, name, replacement)


def uninstall():
    global _on_change
    for instance in list(_adapters):
        _detach(instance)
    while _hooks:
        owner, name, original, replacement = _hooks.pop()
        if owner.__dict__[name] is replacement:
            setattr(owner, name, original)
    _on_change = None
