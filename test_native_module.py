# -*- coding: utf-8 -*-
"""Check the on-disk native extension with ctypes unavailable."""
import imp
import os
import sys

sys.modules['_ctypes'] = None
path = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else 'build/_wot_native_ime.pyd')
ime = imp.load_dynamic('_wot_native_ime', path)
assert ime.ImeStatus() == 0
assert ime.ImeProfile() is None
assert not hasattr(ime, 'ImeProfileNames')
assert not hasattr(ime, 'ImeProfileKey')
assert not hasattr(ime, 'ImeMicrosoftPinyin')
assert ime.ImeBattleEnd() is None
assert isinstance(ime.ImeBattleBaseline(), bool)
assert isinstance(ime.ImeBattleHandoff(), basestring)
assert ime.ImeBattleEnd() is None
assert ime.ImeStatus() == 0
assert not hasattr(ime, 'ImeDiagnostics')
assert ime.ImeCandidates() == (-1, [], u'')
try:
    ime.ImeStart(None, None)
except TypeError:
    pass
else:
    raise AssertionError('Native extension accepted missing callbacks')
rects = (20, 20, 20, 40, 10, 10, 100, 100)
ime.ImeSnapshot(1, u'聊天', 2, 2, 0, rects)
try:
    ime.ImeSnapshot(1, u'a\0b', 0, 0, 0, rects)
except ValueError:
    pass
else:
    raise AssertionError('Native extension accepted an embedded NUL')
ime.ImeClear()
ime.ImeTick()
ime.ImeStop()
print('Native extension loaded without _ctypes on Python ' + sys.version.splitlines()[0])
