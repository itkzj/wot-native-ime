"""Cold-start lookup of Chinese IME identities in the mounted Scaleform registry."""

_LANGUAGES = ('ChineseSimplified', 'ChineseTraditional')
_UNUSABLE = ('gfxime_notsupported', 'gfxime_ch_simp', 'gfxime_ch_trad')
_cache = {}


def _normalized(value):
    if isinstance(value, bytes):
        value = value.decode('utf-8')
    return value.strip().lower()


def _records(section):
    # Fields are ordered siblings, with each imeName starting a new record.
    names, tags = [], []
    for field, node in section.items():
        if field == 'imeName':
            if names:
                yield names, tags
            name = _normalized(node.asString)
            names, tags = ([name] if name else []), []
        elif names and field == 'displayName':
            alias = _normalized(node.asString)
            if alias:
                names.append(alias)
        elif names and field == 'Tag':
            tags.append(_normalized(node.asString))
    if names:
        yield names, tags


def stock_names(language=None):
    """Return a frozenset of Unicode strip().lower() names, or None on failure.

    UTF-8 bytes decode strictly. Internal spaces, punctuation and script are
    significant. Pass ChineseSimplified or ChineseTraditional to scope lookup;
    default considers both. Only unambiguous supported names/labels qualify.
    A valid registry with no eligible names returns an empty set. Successful
    queries are cached for the process. Resource failures can be retried.
    """
    if language is not None and language not in _LANGUAGES:
        return None
    if language in _cache:
        return _cache[language]
    try:
        import ResMgr
        root = ResMgr.openSection('gui/flash/ime.xml')
        candidates = {}
        for scope in ((language,) if language else _LANGUAGES):
            section = root['language/' + scope]
            if section is None:
                return None
            for names, tags in _records(section):
                tag = tags[0] if len(tags) == 1 else ''
                supported = tag.startswith('gfxime_') and tag != 'gfxime_' and tag not in _UNUSABLE
                for name in names:
                    candidates[name] = supported and candidates.get(name, True)
        result = frozenset(name for name, supported in candidates.items() if supported)
    except Exception:
        # ResMgr is a client extension. Missing or unreadable resources do not
        # prove the active IME unsupported, and must never poison the cache.
        return None
    _cache[language] = result
    return result
