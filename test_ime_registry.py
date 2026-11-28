# -*- coding: utf-8 -*-
"""Run with Python 2.7 and optionally pass the client's gui-part3.pkg."""
from __future__ import print_function
import sys
import types
import xml.etree.ElementTree as ET
import zipfile

import wot_native_ime_registry as registry


class Section(object):
    """Expose the ordered, duplicate-preserving DataSection interface."""
    def __init__(self, node):
        self.node = node

    def __getitem__(self, path):
        child = self.node.find(path)
        return None if child is None else Section(child)

    def items(self):
        return [(child.tag, Section(child)) for child in self.node]

    @property
    def asString(self):
        return (self.node.text or u'').encode('utf-8')


def mount(xml):
    registry._cache.clear()
    calls = []
    root = Section(ET.fromstring(xml))
    def open_section(path):
        calls.append(path)
        assert path == 'gui/flash/ime.xml'
        return root
    sys.modules['ResMgr'] = types.ModuleType('ResMgr')
    sys.modules['ResMgr'].openSection = open_section
    return calls


def test_registry():
    calls = mount(u'''<data><language><ChineseSimplified>
    <imeName>  AbC.IME </imeName><displayName>全 拼</displayName><Tag>GFxIME_Abc</Tag>
    <imeName>abc.ime</imeName><Tag>gfxime_abc</Tag>
    <imeName>bad</imeName><Tag>GFxIME_NotSupported</Tag>
    <imeName>untagged</imeName><imeName>CONFLICT</imeName><Tag>GFxIME_X</Tag>
    <imeName>different</imeName><displayName>Conflict</displayName><Tag>GFxIME_Y</Tag>
    <imeName>keyboard</imeName><displayName>Generic</displayName><Tag>GFxIME_Ch_Simp</Tag>
    </ChineseSimplified><ChineseTraditional><imeName>繁體</imeName><imeGuid>GUID</imeGuid><Tag>GFxIME_T</Tag>
    <imeName>bad</imeName><Tag>GFxIME_T</Tag></ChineseTraditional>
    <Japanese><imeName>jp</imeName><Tag>GFxIME_J</Tag></Japanese></language></data>'''.encode('utf-8'))
    expected = frozenset((u'abc.ime', u'全 拼', u'conflict', u'different', u'繁體'))
    manager = sys.modules['ResMgr']
    open_section = manager.openSection
    manager.openSection = lambda path: None
    assert registry.stock_names() is None
    manager.openSection = open_section
    assert registry.stock_names() == expected
    assert registry.stock_names() == expected and len(calls) == 1
    assert registry.stock_names('ChineseTraditional') == frozenset((u'繁體', u'bad'))
    assert registry.stock_names('ChineseSimplified') == expected - set((u'繁體',))
    mount('<data><language><ChineseSimplified/></language></data>')
    assert registry.stock_names() is None
    assert registry.stock_names('ChineseSimplified') == frozenset()


def test_client(package):
    with zipfile.ZipFile(package) as source:
        mount(source.read('gui/flash/ime.xml'))
    names = registry.stock_names('ChineseSimplified')
    for name in (u'搜狗输入法', u'Sogou Pinyin', u'SOGOUPY.IME', u'中文 - QQ拼音输入法',
                 u'QQPINYIN.IME', u'中文 - QQ五笔输入法', u'Microsoft Pinyin', u'Microsoft Wubi'):
        assert name.lower() in names, name
    for name in (u'Unknown Example IME', u'Chinese (Simplified)',
                 u'Chinese (Simplified) - NeiMa'):
        assert name.lower() not in names, name
    print('client registry: %d simplified, %d traditional, %d combined' %
          (len(names), len(registry.stock_names('ChineseTraditional')), len(registry.stock_names())))


if __name__ == '__main__':
    test_registry()
    if len(sys.argv) > 1:
        test_client(sys.argv[1])
    print('registry checks passed')
