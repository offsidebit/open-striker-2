#!/usr/bin/env python3
"""Compare each rewrite's stack frame with its original's (docs/08, "Rules that keep a rewrite exact").

A rewrite that calls game code must do so at the original's stack depth: some callees read stack words they never
wrote. For every VS2_GAME_FUNCTION binding whose native function calls the game (call_game / tail_call_game), this
counts the bytes the original pushes before its first call (mov.l rN,@-r15, sts.l pr/macl, fmov.s frN,@-r15,
add #-k,r15, stack arguments included) and compares them with the GuestFrames and PushedWords the rewrite opens
before its first call_game. Differences are candidates for review, not proof (a frame opened in a scope that closes
before the call, a call reached only on some paths).

    tools/frame_lint.py [src/game/...cpp ...]     (default: every file under src/game)
"""
import glob
import re
import sys

GEN = 'gen/recomp'
PUSH = re.compile(r'(?:mov\.l r\d+,@-r15|sts\.l (?:pr|macl|mach),@-r15|fmov\.s fr\d+,@-r15|'
                  r'mov\.l fr\d+,@-r15)')
GROW = re.compile(r'add #-(\d+),r15')
CALL = re.compile(r'\b(?:jsr|bsr|bsrf)\b')
BINDING = re.compile(r'^VS2_GAME_FUNCTION\(0x([0-9A-Fa-f]{8}),\s*(\w+),\s*([\w:]+)\)', re.M)


def original_listings():
    """address -> list of instruction texts, in listing order."""
    listings, current = {}, None
    for path in glob.glob(f'{GEN}/*.cpp'):
        for line in open(path, errors='replace'):
            m = re.match(r'  RC_ENTER\(c, 0x([0-9a-f]{8})u\)', line)
            if m:
                current = listings.setdefault(m.group(1), [])
                continue
            if current is not None:
                if line.startswith('}'):
                    current = None
                    continue
                m = re.search(r'// (0c[0-9a-f]{6})  (.*)', line)
                if m:
                    current.append((m.group(1), m.group(2)))
    return listings


def pushed_before_first_call(address, instructions):
    """Bytes pushed from the entry point to the first call, in listing order. A generated body can start with code
    the function branches to (laid out before it), so counting starts at the entry address. None: no call, or a
    stack adjustment by a register (add rN,r15) the listing cannot size."""
    total = 0
    started = False
    for at, text in instructions:
        started = started or at == address
        if not started:
            continue
        if re.search(r'add r\d+,r15', text):
            return None
        for part in text.split(';'):   # "bra x ;  mov.l r2,@-r15  (delay slot)"
            if PUSH.search(part):
                total += 4
            m = GROW.search(part)
            if m:
                total += int(m.group(1))
        if CALL.search(text.split(';')[0]):
            return total
    return None   # no call


def function_body(text, name):
    m = re.search(r'^[\w:<>, ]+?\b%s\([^;{]*\)\s*(?:const\s*)?\{' % re.escape(name), text, re.M)
    if not m:
        return None
    depth, i = 0, m.end() - 1
    for j in range(i, len(text)):
        if text[j] == '{':
            depth += 1
        elif text[j] == '}':
            depth -= 1
            if depth == 0:
                return text[i:j + 1]
    return None


def resolve(expr, scopes):
    """Evaluates a frame size written with integer constants (kFrameBytes = 5 * 4 + 4, ...)."""
    for _ in range(4):
        for scope in scopes:
            for name, value in re.findall(r'\b(k\w+)\s*=\s*([0-9a-fA-FxXu\s*+()-]+?)\s*[,;]', scope):
                expr = re.sub(r'\b%s\b' % name, '(' + value.replace('u', '') + ')', expr)
    return int(eval(expr, {'__builtins__': {}}))


def depth_at_first_call(body, file_text):
    """Bytes of every GuestFrame and PushedWords opened before the rewrite's first game call."""
    first_call = re.search(r'\b(?:tail_)?call_game\b', body)
    prefix = body[:first_call.start()] if first_call else body
    total = 0
    try:
        for expr in re.findall(r'GuestFrame\s+\w+\s*[({]\s*([^)}]+)[)}]', prefix):
            total += resolve(expr.strip(), (body, file_text))
    except Exception:
        return None
    for words in re.findall(r'PushedWords\s+\w+\s*\{([^}]*)\}', prefix):
        total += 4 * len([w for w in words.split(',') if w.strip()])
    return total


def main():
    files = sys.argv[1:] or sorted(glob.glob('src/game/**/*.cpp', recursive=True))
    listings = original_listings()
    findings = 0
    for path in files:
        text = open(path).read()
        for address, symbol, native in BINDING.findall(text):
            body = function_body(text, native.split('::')[-1])
            if body is None or not re.search(r'\b(?:tail_)?call_game\b', body):
                continue
            pushed = pushed_before_first_call(address.lower(), listings.get(address.lower(), []))
            if pushed is None:
                continue
            depth = depth_at_first_call(body, text)
            if depth != pushed:
                findings += 1
                print(f'{path}: {symbol} (0x{address}): original is {pushed} bytes deep at its first call, '
                      f'rewrite {depth if depth is not None else "?"}')
    print(f'{findings} candidates', file=sys.stderr)


if __name__ == '__main__':
    main()
