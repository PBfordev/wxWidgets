#!/usr/bin/env python3
#
# Losslessly minify SVG data embedded in C headers created by bin2c.py.
#
# The headers in art/tango contain Tango icons already minified by svgo, but
# their style attributes are still full of Inkscape defaults. This script
# removes only what cannot affect rendering, both per the SVG specification and
# with nanosvg (which copies every property from the parent element instead of
# inheriting only the inheritable ones), and writes the headers back in exactly
# the format bin2c.py produces.
#
# What is changed:
#  - style declarations equal to their default or inherited value are removed
#    (e.g. stroke-opacity:1, stroke-miterlimit:4, display:inline, ...);
#  - declarations without effect are removed: color (if currentColor is not
#    used), marker* (if there are no markers), font and text properties (if
#    there is no text), overflow on non-viewport elements, stroke properties of
#    shapes without stroke and fill properties of shapes without fill;
#  - the remaining declarations are written either as a style attribute or as
#    presentation attributes, whichever is shorter;
#  - unreferenced and duplicate gradients, offset="0" of gradient stops, unused
#    ids and the version and xml:space attributes of the root are removed.
#
# Numbers are never rounded: even rounding opacity or stroke-width values
# visibly changes some icons.
#
# Usage: minify_svg_headers.py [-o OUTDIR] [--svg-dir DIR] header.h...
#
# Without -o, the headers are rewritten in place. --svg-dir additionally saves
# the minified SVG files, e.g. for checking them with an SVG renderer.

import argparse
import os
import re
import sys

# --- bin2c.py header format -------------------------------------------------

HEADER_RE = re.compile(r'/\* (\S+) - (\d+) bytes \*/\s*'
                       r'static const unsigned char (\w+)\[\] = \{')


def read_header(path):
    with open(path, encoding='ascii') as f:
        text = f.read()
    m = HEADER_RE.match(text)
    if not m:
        raise ValueError('%s: not a bin2c.py header' % path)
    body = text[m.end():]
    data = bytes(int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{2})', body))
    if len(data) != int(m.group(2)):
        raise ValueError('%s: size mismatch' % path)
    return m.group(1), m.group(3), data


def format_header(filename, varname, data):
    # Same output as "bin2c.py file" (with LF line endings).
    text = '/* %s - %d bytes */\nstatic const unsigned char %s[] = {\n' % (
        filename, len(data), varname)
    for i, byte in enumerate(data):
        if i % 16 == 0:
            text += '\n   '
        text += ' 0x%02x' % byte
        if i != len(data) - 1:
            text += ','
    return text + '\n};\n'


# --- minimal XML handling preserving svgo output ----------------------------

TAG_RE = re.compile(r'<(/?)([A-Za-z_][\w:.-]*)((?:\s+[\w:.-]+\s*=\s*"[^"]*")*)'
                    r'\s*(/?)>')
ATTR_RE = re.compile(r'([\w:.-]+)\s*=\s*"([^"]*)"')


class Node:
    def __init__(self, name, attrs, parent):
        self.name = name
        self.attrs = attrs          # list of (name, value), order preserved
        self.parent = parent
        self.children = []
        self.decls = {}


def parse(text):
    root = Node('#doc', [], None)
    cur = root
    pos = 0
    for m in TAG_RE.finditer(text):
        if text[pos:m.start()].strip():
            raise ValueError('text content or unsupported markup: %r'
                             % text[pos:m.start()][:40])
        pos = m.end()
        close, name, attrs, selfclose = m.groups()
        if close:
            if cur.name != name:
                raise ValueError('mismatched </%s>' % name)
            cur = cur.parent
            continue
        node = Node(name, ATTR_RE.findall(attrs), cur)
        cur.children.append(node)
        if not selfclose:
            cur = node
    if text[pos:].strip() or cur is not root:
        raise ValueError('unsupported or malformed SVG')
    return root


def serialize(root):
    out = []

    def write(n):
        a = ''.join(' %s="%s"' % kv for kv in n.attrs)
        if n.children:
            out.append('<%s%s>' % (n.name, a))
            for c in n.children:
                write(c)
            out.append('</%s>' % n.name)
        else:
            # nanosvg reads the tag name up to whitespace, so "<stop/>" would
            # be parsed as an element called "stop/": keep a space.
            out.append('<%s%s/>' % (n.name, a or ' '))

    for c in root.children:
        write(c)
    return ''.join(out)


def walk(n):
    yield n
    for c in n.children:
        yield from walk(c)


def local(name):
    return name.split(':')[-1]


# --- style properties -------------------------------------------------------

# Inherited properties and their initial values.
INHERITED = {
    'fill': '#000', 'fill-opacity': '1', 'fill-rule': 'nonzero',
    'stroke': 'none', 'stroke-width': '1', 'stroke-opacity': '1',
    'stroke-linecap': 'butt', 'stroke-linejoin': 'miter',
    'stroke-miterlimit': '4', 'stroke-dasharray': 'none',
    'stroke-dashoffset': '0', 'clip-rule': 'nonzero',
    'visibility': 'visible', 'color': None,
    'marker': 'none', 'marker-start': 'none', 'marker-mid': 'none',
    'marker-end': 'none',
}
# Non-inherited properties and their initial values.
NON_INHERITED = {
    'opacity': '1', 'stop-color': '#000', 'stop-opacity': '1',
    'display': 'inline', 'overflow': 'visible', 'filter': 'none',
}
TEXT_PROPS = {'font-family', 'font-size', 'font-style', 'font-variant',
              'font-weight', 'font-stretch', 'text-align', 'line-height',
              'writing-mode', 'text-anchor'}
MARKER_PROPS = ('marker', 'marker-start', 'marker-mid', 'marker-end')
STYLE_PROPS = set(INHERITED) | set(NON_INHERITED) | TEXT_PROPS
NUM_PROPS = {'opacity', 'fill-opacity', 'stroke-opacity', 'stop-opacity',
             'stroke-width', 'stroke-miterlimit', 'stroke-dashoffset'}
SHAPES = {'path', 'rect', 'circle', 'ellipse', 'line', 'polyline', 'polygon'}
STROKE_ONLY = {'stroke-width', 'stroke-opacity', 'stroke-linecap',
               'stroke-linejoin', 'stroke-miterlimit', 'stroke-dasharray',
               'stroke-dashoffset'}
VIEWPORT_ELEMENTS = {'svg', 'symbol', 'image', 'marker', 'pattern',
                     'foreignObject'}
GRADIENTS = ('linearGradient', 'radialGradient')
NAMED_COLORS = {'black': '#000', 'white': '#fff'}


def norm_number(s):
    """Canonical form of a number without changing its value ("1px" -> "1",
    "0.5" -> ".5")."""
    m = re.fullmatch(r'(-?[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)(px)?', s)
    if not m:
        return s
    v = float(m.group(1))
    r = repr(v)
    if 'e' in r or float(r) != v:
        return s
    if r.endswith('.0'):
        r = r[:-2]
    if r.startswith('0.'):
        r = r[1:]
    elif r.startswith('-0.'):
        r = '-' + r[2:]
    return r


def norm_color(v):
    if v.startswith('url('):
        return v                # ids are case-sensitive
    v = NAMED_COLORS.get(v.lower(), v.lower())
    m = re.fullmatch(r'#([0-9a-f])\1([0-9a-f])\2([0-9a-f])\3', v)
    return '#' + ''.join(m.groups()) if m else v


def norm(prop, v):
    v = v.strip()
    if prop in NUM_PROPS:
        return norm_number(v)
    if prop in ('fill', 'stroke', 'stop-color', 'color'):
        return norm_color(v)
    return v


class Context:
    def __init__(self, text, root):
        names = {local(n.name) for n in walk(root)}
        self.uses_current_color = 'currentcolor' in text.lower()
        self.has_markers = 'marker' in names
        self.has_text = bool(names & {'text', 'tspan', 'textPath'})


def collect_decls(n):
    """Merge presentation attributes and style (style wins) into n.decls."""
    keep, decls, style = [], {}, None
    for k, v in n.attrs:
        if k == 'style':
            style = v
        elif k in STYLE_PROPS and local(n.name) != 'svg':
            decls[k] = v
        else:
            keep.append((k, v))
    for d in (style or '').split(';'):
        if d.strip():
            k, v = d.split(':', 1)
            decls[k.strip()] = v
    n.decls = {k: norm(k, v) for k, v in decls.items()}
    n.attrs = keep


def minify_node(n, spec_parent, nsvg_parent, ctx):
    """spec_parent: values inherited per the spec; nsvg_parent: per nanosvg."""
    loc = local(n.name)
    d = n.decls

    if not ctx.has_text:
        for p in TEXT_PROPS:
            d.pop(p, None)
    if not ctx.uses_current_color:
        d.pop('color', None)
    if not ctx.has_markers:
        for p in MARKER_PROPS:
            if d.get(p) == 'none':
                del d[p]
    # Only "display:none" matters for SVG graphics; nanosvg only checks it too.
    if d.get('display', 'none') != 'none' and \
            nsvg_parent.get('display', 'inline') != 'none':
        del d['display']
    if loc not in VIEWPORT_ELEMENTS:
        d.pop('overflow', None)

    spec = {p: d.get(p, spec_parent.get(p, init))
            for p, init in INHERITED.items()}
    spec.update({p: d.get(p, init) for p, init in NON_INHERITED.items()})
    nsvg = dict(nsvg_parent)
    nsvg.update(d)

    # Drop values equal to what the element would get anyway.
    for p in list(d):
        if p in INHERITED:
            spec_default = spec_parent.get(p, INHERITED[p])
        elif p in NON_INHERITED:
            spec_default = NON_INHERITED[p]
        else:
            continue
        nsvg_default = nsvg_parent.get(p, INHERITED.get(p, NON_INHERITED.get(p)))
        if d[p] == spec_default == nsvg_default:
            del d[p]

    # Properties without effect on a leaf shape.
    if loc in SHAPES and not n.children:
        def none_in_both(p, init):
            return spec[p] == 'none' and nsvg.get(p, init) == 'none'
        if none_in_both('stroke', 'none'):
            for p in STROKE_ONLY:
                d.pop(p, None)
        else:
            if spec['stroke-linejoin'] != 'miter' and \
                    nsvg.get('stroke-linejoin', 'miter') != 'miter':
                d.pop('stroke-miterlimit', None)
            if none_in_both('stroke-dasharray', 'none'):
                d.pop('stroke-dashoffset', None)
        if none_in_both('fill', '#000'):
            d.pop('fill-opacity', None)
            d.pop('fill-rule', None)

    for c in n.children:
        collect_decls(c)
        minify_node(c, spec, nsvg, ctx)

    # Write the remaining declarations in the shorter form.
    if d:
        items = list(d.items())
        style = ';'.join('%s:%s' % kv for kv in items)
        if sum(len(' %s="%s"' % kv) for kv in items) <= len(' style="%s"' % style):
            n.attrs += items
        else:
            n.attrs.append(('style', style))


def referenced_ids(root):
    text = serialize(root)
    return set(re.findall(r'url\(#([\w.-]+)\)', text)) | \
        set(re.findall(r'href="#([\w.-]+)"', text))


def remove_dead_gradients(root):
    while True:
        refs = referenced_ids(root)
        removed = False
        for n in list(walk(root)):
            for c in list(n.children):
                if local(c.name) in GRADIENTS and dict(c.attrs).get('id') not in refs:
                    n.children.remove(c)
                    removed = True
        if not removed:
            return


def dedup_gradients(root):
    while True:
        seen, mapping = {}, {}
        for n in walk(root):
            if local(n.name) in GRADIENTS:
                attrs = dict(n.attrs)
                gid = attrs.pop('id', None)
                tmp = Node('#doc', [], None)
                tmp.children = n.children
                key = (n.name, tuple(sorted(attrs.items())), serialize(tmp))
                if gid in (None, ''):
                    continue
                if key in seen:
                    mapping[gid] = seen[key]
                else:
                    seen[key] = gid
        if not mapping:
            return
        for n in walk(root):
            new = []
            for k, v in n.attrs:
                for old, keep in mapping.items():
                    v = v.replace('url(#%s)' % old, 'url(#%s)' % keep)
                    if v == '#' + old:
                        v = '#' + keep
                new.append((k, v))
            n.attrs = new
        remove_dead_gradients(root)


def minify_svg(text):
    # Merging gradients can make more declarations redundant, so repeat until
    # nothing changes any more.
    while True:
        out = minify_svg_once(text)
        if out == text:
            return out
        text = out


def minify_svg_once(text):
    root = parse(text)
    names = {local(n.name) for n in walk(root)}
    if names & {'style', 'use', 'symbol', 'switch'} or \
            any(k == 'class' for n in walk(root) for k, _ in n.attrs):
        raise ValueError('uses <style>, class, <use>, <symbol> or <switch>, '
                         'which this script does not handle')
    if len(root.children) != 1 or local(root.children[0].name) != 'svg':
        raise ValueError('no single <svg> root element')

    svg = root.children[0]
    svg.attrs = [(k, v) for k, v in svg.attrs
                 if k not in ('version', 'xml:space')]
    collect_decls(svg)
    minify_node(svg, {}, {}, Context(text, root))

    for n in walk(root):
        if local(n.name) == 'stop':
            n.attrs = [(k, v) for k, v in n.attrs
                       if not (k == 'offset' and v in ('0', '0%'))]
    remove_dead_gradients(root)
    dedup_gradients(root)

    refs = referenced_ids(root)
    for n in walk(root):
        n.attrs = [(k, v) for k, v in n.attrs if k != 'id' or v in refs]
    return serialize(root)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('headers', nargs='+', help='bin2c.py headers')
    ap.add_argument('-o', '--outdir', help='output directory (default: in place)')
    ap.add_argument('--svg-dir', help='also save the minified SVG files here')
    args = ap.parse_args()

    total_in = total_out = 0
    for path in args.headers:
        filename, varname, data = read_header(path)
        try:
            svg = minify_svg(data.decode('utf-8'))
        except ValueError as e:
            sys.exit('%s: %s' % (path, e))
        out = svg.encode('utf-8')
        total_in += len(data)
        total_out += len(out)
        print('%-32s %7d -> %7d' % (os.path.basename(path), len(data), len(out)))

        dest = os.path.join(args.outdir, os.path.basename(path)) \
            if args.outdir else path
        if args.outdir:
            os.makedirs(args.outdir, exist_ok=True)
        with open(dest, 'w', encoding='ascii', newline='\n') as f:
            f.write(format_header(filename, varname, out))
        if args.svg_dir:
            os.makedirs(args.svg_dir, exist_ok=True)
            with open(os.path.join(args.svg_dir, filename), 'wb') as f:
                f.write(out)

    if total_in:
        print('total %d -> %d bytes (%.1f%% smaller)'
              % (total_in, total_out, 100.0 * (total_in - total_out) / total_in))


if __name__ == '__main__':
    main()
