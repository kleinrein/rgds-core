"""Puzzle pack (apps/puzzles): the host build run headless with the kit's --frames/--press/--tap/--drag/--shot and the
app's own --script/--dump/--seed; the rules of the four games (the app's --self-test, then independent checks here:
every Sudoku the generator makes is solved again by a solver written here and must have one answer and the asked-for
difficulty; every picture of Picture logic is solved again line by line by a solver written here; Mines' first cell
and flood fill are checked against a flood fill written here); each game played by pad alone and by touch alone;
resume after a quit and after SIGTERM; screenshots of every screen at 640x480 and 1024x768 in light and dark; idle
CPU; and the device zip passing apps.py check/install.

PUZZLES_SHOTS=DIR keeps the screenshots in DIR to look at."""
from functools import lru_cache
import os
from pathlib import Path
import resource
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'build/apps/host/puzzles/puzzles'
ZIP = ROOT / 'build/apps/puzzles.zip'


def build(target):
    subprocess.run(
        [sys.executable, str(ROOT / 'tools/build_apps.py'), target, '--app', 'puzzles'],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True
    )


# ---- independent solvers --------------------------------------------------------------------------------------


def sudoku_count(grid, limit=2):
    """Solutions of an 81-character puzzle, up to `limit` (plain backtracking, fewest candidates first)."""
    cells = [int(c) for c in grid]
    rows, cols, boxes = [set() for _ in range(9)], [set() for _ in range(9)], [set() for _ in range(9)]
    for i, v in enumerate(cells):
        if v:
            r, c, b = i // 9, i % 9, i // 27 * 3 + i % 9 // 3
            if v in rows[r] or v in cols[c] or v in boxes[b]: return 0
            rows[r].add(v), cols[c].add(v), boxes[b].add(v)
    found = [0]

    def search():
        best, options = -1, None
        for i, v in enumerate(cells):
            if v: continue
            r, c, b = i // 9, i % 9, i // 27 * 3 + i % 9 // 3
            opts = [d for d in range(1, 10) if d not in rows[r] and d not in cols[c] and d not in boxes[b]]
            if not opts: return
            if options is None or len(opts) < len(options): best, options = i, opts
            if len(opts) == 1: break
        if best < 0:
            found[0] += 1
            return
        r, c, b = best // 9, best % 9, best // 27 * 3 + best % 9 // 3
        for d in options:
            cells[best] = d
            rows[r].add(d), cols[c].add(d), boxes[b].add(d)
            search()
            rows[r].discard(d), cols[c].discard(d), boxes[b].discard(d)
            cells[best] = 0
            if found[0] >= limit: return

    search()
    return found[0]


def sudoku_singles(grid):
    """Solves with naked and hidden singles only; returns the grid as far as that gets."""
    cells = [int(c) for c in grid]
    units = [[r * 9 + c for c in range(9)] for r in range(9)] + [[r * 9 + c for r in range(9)] for c in range(9)]
    units += [[(b // 3 * 3 + k // 3) * 9 + b % 3 * 3 + k % 3 for k in range(9)] for b in range(9)]
    peers = [set(j for u in units if i in u for j in u) - {i} for i in range(81)]
    while True:
        cand = [set(range(1, 10)) - {cells[j] for j in peers[i]} if not cells[i] else set() for i in range(81)]
        moved = False
        for i in range(81):
            if not cells[i] and len(cand[i]) == 1:
                cells[i] = cand[i].pop()
                moved = True
        if moved: continue
        for u in units:
            for d in range(1, 10):
                if any(cells[i] == d for i in u): continue
                where = [i for i in u if d in cand[i]]
                if len(where) == 1:
                    cells[where[0]] = d
                    moved = True
        if not moved: return ''.join(map(str, cells))


def runs(line):
    out, n = [], 0
    for v in line:
        if v: n += 1
        elif n:
            out.append(n)
            n = 0
    if n: out.append(n)
    return out


def solve_line(clue, known):
    """Every placement of the clue that fits the known cells (-1 unknown); the cells they all agree on."""
    n, k = len(known), len(clue)

    @lru_cache(None)
    def fits(i, j):
        if j == k: return all(known[t] != 1 for t in range(i, n))
        if i < n and known[i] != 1 and fits(i + 1, j): return True
        L = clue[j]
        if i + L <= n and all(known[t] != 0 for t in range(i, i + L)):
            if i + L == n: return j + 1 == k
            return known[i + L] != 1 and fits(i + L + 1, j + 1)
        return False

    if not fits(0, 0): return None
    can_fill, can_empty, seen, stack = [False] * n, [False] * n, set(), [(0, 0)]
    while stack:
        i, j = stack.pop()
        if (i, j) in seen: continue
        seen.add((i, j))
        if j == k:
            for t in range(i, n):
                can_empty[t] = True
            continue
        if i < n and known[i] != 1 and fits(i + 1, j):
            can_empty[i] = True
            stack.append((i + 1, j))
        L = clue[j]
        if i + L <= n and all(known[t] != 0 for t in range(i, i + L)):
            if i + L == n:
                if j + 1 == k:
                    for t in range(i, n):
                        can_fill[t] = True
            elif known[i + L] != 1 and fits(i + L + 1, j + 1):
                for t in range(i, i + L):
                    can_fill[t] = True
                can_empty[i + L] = True
                stack.append((i + L + 1, j + 1))
    return [-1 if a and b else 1 if a else 0 for a, b in zip(can_fill, can_empty)]


def line_solve(picture):
    h, w = len(picture), len(picture[0])
    rows = [runs(r) for r in picture]
    cols = [runs([picture[y][x] for y in range(h)]) for x in range(w)]
    g = [[-1] * w for _ in range(h)]
    changed = True
    while changed:
        changed = False
        for y in range(h):
            r = solve_line(tuple(rows[y]), tuple(g[y]))
            if r is None: return None
            if r != g[y]: g[y], changed = r, True
        for x in range(w):
            col = [g[y][x] for y in range(h)]
            r = solve_line(tuple(cols[x]), tuple(col))
            if r is None: return None
            if r != col:
                for y in range(h):
                    g[y][x] = r[y]
                changed = True
    return g


# ---- the app ------------------------------------------------------------------------------------------------------


@unittest.skipUnless(shutil.which('sdl2-config'), 'SDL2 headers are needed for the host build')
class PuzzlesApp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build('host')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.data = self.root / 'data'
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', RGDS_APP_DATA=str(self.data))
        for name in ('RGDS_DATA', 'RGDS_APPKIT_THEME', 'RGDS_APPKIT_LANGUAGE', 'RGDS_PANEL_WIDTH', 'RGDS_PANEL_HEIGHT'):
            self.env.pop(name, None)

    def tearDown(self):
        self.temp.cleanup()

    def run_app(self, *args, timeout=90):
        result = subprocess.run(
            [str(HOST), *args], env=self.env, capture_output=True, text=True, timeout=timeout, cwd=self.temp.name
        )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertNotIn('not understood', result.stderr)
        return result

    def dump(self):
        """{'mode': int, game: {field: value}} from --dump."""
        out = {}
        for line in self.run_app('--dump').stdout.splitlines():
            if line.startswith('mode='):
                out.update({k: v for k, v in (w.split('=', 1) for w in line.split())})
                continue
            words = line.split(' ')
            if words[0] == 'stats':
                out.setdefault('stats', {})[words[1]] = [float(v) for v in words[2].split(',')]
                continue
            if words[0] == 'solitaire':
                fields = dict(w.split('=', 1) for w in words[2:] if '=' in w)
                fields['game'] = words[1]
                out['solitaire'] = fields
            else:
                out[words[0]] = dict(w.split('=', 1) for w in words[1:] if '=' in w)
        return out

    # ---- rules --------------------------------------------------------------------------------------------------

    def test_self_test(self):
        result = subprocess.run([str(HOST), '--self-test'], capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn('0 failed', result.stdout)
        self.assertGreaterEqual(result.stdout.count('ok  '), 40)

    def test_sudoku_generator_unique_and_graded(self):
        for level in (1, 2, 3, 4):
            with self.subTest(level=level):
                out = self.run_app('--sudoku', str(level), '6', str(level * 7919)).stdout.split('\n')
                rows = [line.split() for line in out if line.strip()]
                self.assertEqual(len(rows), 6)
                for given, solution, grade, _attempts, ms in rows:
                    self.assertEqual(int(grade), level)
                    self.assertEqual(sudoku_count(given), 1, given)
                    self.assertTrue(all(g in '0' + s for g, s in zip(given, solution)))
                    # The solution is a valid grid.
                    for unit in (
                        [solution[r * 9:r * 9 + 9] for r in range(9)] + [solution[c::9] for c in range(9)] + [
                            ''.join(solution[(b // 3 * 3 + k // 3) * 9 + b % 3 * 3 + k % 3] for k in range(9))
                            for b in range(9)
                        ]
                    ):
                        self.assertEqual(sorted(unit), list('123456789'))
                    # Easy falls to singles alone; the harder levels do not.
                    by_singles = sudoku_singles(given)
                    if level == 1: self.assertEqual(by_singles, solution)
                    else: self.assertNotEqual(by_singles, solution)
                    clues = sum(c != '0' for c in given)
                    self.assertGreaterEqual(clues, 34 if level == 1 else 17)
                    # Fast enough for an A55 core (and it runs on a worker thread there).
                    self.assertLess(float(ms), 1500)

    def test_nonograms_uniquely_line_solvable(self):
        names = set()
        out = self.run_app('--nonograms').stdout.splitlines()
        self.assertGreaterEqual(len(out), 30)
        for line in out:
            words = line.split(' ')
            rows = words[-1].split('/')
            name = ' '.join(words[:-3])
            w, h = int(words[-3]), int(words[-2])
            with self.subTest(picture=name):
                names.add(name)
                self.assertTrue(5 <= w <= 15 and 5 <= h <= 15)
                self.assertEqual((len(rows), {len(r) for r in rows}), (h, {w}))
                picture = [[1 if c == '#' else 0 for c in r] for r in rows]
                self.assertEqual(line_solve(picture), picture)
        self.assertEqual(len(names), len(out))

    def test_mines_first_cell_safe_and_flood_fill(self):
        for w, h, m in ((9, 9, 10), (16, 16, 40), (30, 16, 99)):
            for seed in range(1, 13):
                x, y = (seed * 7) % w, (seed * 5) % h
                with self.subTest(size=(w, h), seed=seed):
                    lines = self.run_app('--mines', str(w), str(h), str(m), str(seed), str(x),
                                         str(y)).stdout.split('\n')
                    mines = [l.split(' ')[0] for l in lines if l]
                    opened = [l.split(' ')[1] for l in lines if l]
                    self.assertEqual(sum(r.count('*') for r in mines), m)
                    for dy in (-1, 0, 1):
                        for dx in (-1, 0, 1):
                            if 0 <= x + dx < w and 0 <= y + dy < h: self.assertEqual(mines[y + dy][x + dx], '.')

                    def count(cx, cy):
                        return sum(
                            mines[cy + dy][cx + dx] == '*' for dy in (-1, 0, 1) for dx in (-1, 0, 1)
                            if 0 <= cx + dx < w and 0 <= cy + dy < h
                        )

                    want, stack = {(x, y)}, [(x, y)]
                    while stack:
                        cx, cy = stack.pop()
                        if count(cx, cy): continue
                        for dy in (-1, 0, 1):
                            for dx in (-1, 0, 1):
                                n = (cx + dx, cy + dy)
                                if 0 <= n[0] < w and 0 <= n[1] < h and n not in want and mines[n[1]][n[0]] == '.':
                                    want.add(n)
                                    stack.append(n)
                    got = {(cx, cy) for cy in range(h) for cx in range(w) if opened[cy][cx] == 'o'}
                    self.assertEqual(got, want)
                    self.assertGreater(len(got), 1)

    # ---- playing ------------------------------------------------------------------------------------------------

    @staticmethod
    def piles(game):
        """The solitaire save: [(down, [cards])] for the 13 piles."""
        fields = game.split(';')[6:]
        alphabet = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop'
        return [(int(f.split(':')[0]), [alphabet.index(c) for c in f.split(':')[1]]) for f in fields]

    @staticmethod
    def fits_tableau(card, onto):
        red = lambda c: c // 13 in (1, 2)
        return red(card) != red(onto) and card % 13 + 1 == onto % 13

    def test_solitaire_by_touch(self):
        self.run_app('--frames', '3', '--seed', '20', '--script', 'open solitaire; solitaire new 1')
        before = self.dump()['solitaire']
        piles = self.piles(before['game'])
        tops = [tuple(int(v) for v in t.split(',')) for t in before['tops'].split(';')]
        # Tap the stock in the strip: one card turns.
        self.run_app('--frames', '6', '--tap', '40,40')
        after = self.piles(self.dump()['solitaire']['game'])
        self.assertEqual((len(after[0][1]), len(after[1][1])), (23, 1))
        # A legal tableau move by a tap on the card (its best place), and an illegal one by a drag that comes back.
        legal = [
            (a, b) for a in range(7) for b in range(7)
            if a != b and self.fits_tableau(piles[6 + a][1][-1], piles[6 + b][1][-1])
        ]
        if legal:
            a, _ = legal[0]
            x, y = tops[a]
            card = piles[6 + a][1][-1]
            self.run_app('--frames', '40', '--tap', '%d,%d' % (x + 42, y + 60))
            moved = self.piles(self.dump()['solitaire']['game'])
            self.assertNotIn(card, moved[6 + a][1])
            self.assertTrue(any(p[1] and p[1][-1] == card for p in moved[2:]))
        state = self.dump()['solitaire']['game']
        now = self.piles(state)
        illegal = [
            (a, b) for a in range(7) for b in range(7)
            if a != b and now[6 + a][1] and now[6 +
                                                b][1] and not self.fits_tableau(now[6 + a][1][-1], now[6 + b][1][-1])
        ]
        a, b = illegal[0]
        x, y = [tuple(int(v) for v in t.split(',')) for t in self.dump()['solitaire']['tops'].split(';')][a]
        bx = 8 + b * 90 + 42
        self.run_app('--frames', '20', '--drag', '%d,%d,%d,%d,10' % (x + 42, y + 60, bx, 300))
        self.assertEqual(self.dump()['solitaire']['game'], state)
        # Undo by its button takes the last move back.
        self.run_app('--frames', '6', '--tap', '525,40')
        self.assertNotEqual(self.dump()['solitaire']['game'], state)

    def test_solitaire_by_pad(self):
        self.run_app('--frames', '3', '--seed', '33', '--script', 'open solitaire; solitaire new 3')
        start = self.piles(self.dump()['solitaire']['game'])
        # X draws three; L undoes it.
        self.run_app('--frames', '6', '--press', 'X')
        drawn = self.piles(self.dump()['solitaire']['game'])
        self.assertEqual((len(drawn[0][1]), len(drawn[1][1])), (21, 3))
        self.run_app('--frames', '6', '--press', 'L')
        self.assertEqual(self.piles(self.dump()['solitaire']['game']), start)
        # Pick up with A, move the cursor, put down with A: only a legal move happens.
        legal = [
            (a, b) for a in range(7) for b in range(7)
            if a != b and self.fits_tableau(start[6 + a][1][-1], start[6 + b][1][-1])
        ]
        if legal:
            a, b = legal[0]
            # The cursor starts on the first column.
            presses = ['RIGHT'] * a + ['A'] + (['RIGHT'] * ((b - a) % 7)) + ['A']
            self.run_app('--frames', '60', '--press', ' '.join(presses))
            moved = self.piles(self.dump()['solitaire']['game'])
            self.assertEqual(moved[6 + b][1][-1], start[6 + a][1][-1])

    def test_solitaire_win_records_stats(self):
        self.run_app(
            '--frames', '400', '--seed', '9', '--script', 'open solitaire; solitaire finish; solitaire auto', '--wait',
            '200', '--press', 'A'
        )
        d = self.dump()
        self.assertEqual(d['solitaire']['won'], '1')
        self.assertEqual(d['stats']['sol1'][:2], [1, 1])

    def test_sudoku_by_pad_and_touch(self):
        self.run_app('--frames', '3', '--seed', '4', '--script', 'open sudoku; sudoku new 1')
        s = self.dump()['sudoku']
        given, solution = s['given'], s['solution']
        empty = [i for i in range(81) if given[i] == '0']
        # Touch: the selected box's cell, then the digit pad. Cell k of the big box is at 16 + k%3*104.
        target = empty[0]
        self.run_app('--frames', '4', '--script', 'sudoku select %d' % target)
        k = (target // 9 % 3) * 3 + target % 3
        cx, cy = 16 + k % 3 * 104 + 52, 12 + k // 3 * 104 + 52
        d = int(solution[target])
        kx, ky = 344 + (d - 1) % 3 * 96 + 44, 12 + (d - 1) // 3 * 107 + 49
        self.run_app('--frames', '8', '--tap', '%d,%d' % (cx, cy), '--tap', '%d,%d' % (kx, ky))
        s = self.dump()['sudoku']
        self.assertEqual(s['value'][target], solution[target])
        self.assertEqual(s['mistakes'], '0')
        # A wrong digit by touch counts a mistake; Undo (by touch) takes it back.
        wrong = 1 + int(solution[empty[1]]) % 9
        self.run_app('--frames', '4', '--script', 'sudoku select %d' % empty[1])
        k = (empty[1] // 9 % 3) * 3 + empty[1] % 3
        kx, ky = 344 + (wrong - 1) % 3 * 96 + 44, 12 + (wrong - 1) // 3 * 107 + 49
        self.run_app(
            '--frames', '8', '--tap', '%d,%d' % (16 + k % 3 * 104 + 52, 12 + k // 3 * 104 + 52), '--tap',
            '%d,%d' % (kx, ky)
        )
        s = self.dump()['sudoku']
        self.assertEqual((s['value'][empty[1]], s['mistakes']), (str(wrong), '1'))
        self.run_app('--frames', '6', '--tap', '%d,%d' % (160 + 2 * 94 + 43, 352 + 52))
        self.assertEqual(self.dump()['sudoku']['value'][empty[1]], '0')
        # Pad: move to the cell, L/R choose the digit, A places it; X pencil, B erase.
        target = empty[2]
        sel = int(self.dump()['sudoku']['sel'])
        presses = []
        dr, dc = target // 9 - sel // 9, target % 9 - sel % 9
        presses += ['DOWN' if dr > 0 else 'UP'] * abs(dr) + ['RIGHT' if dc > 0 else 'LEFT'] * abs(dc)
        self.run_app('--frames', '10', '--press', ' '.join(presses))
        s = self.dump()['sudoku']
        self.assertEqual(int(s['sel']), target)
        # R nine times comes back round to the digit lit now (or 9), then A places it.
        self.run_app('--frames', '30', '--press', ' '.join(['R'] * 9 + ['A']))
        placed = self.dump()['sudoku']['value'][target]
        self.assertNotEqual(placed, '0')
        self.run_app('--frames', '6', '--press', 'B')
        self.assertEqual(self.dump()['sudoku']['value'][target], '0')
        self.run_app('--frames', '6', '--press', 'X A X')
        notes = self.dump()['sudoku']['notes'].split(',')
        self.assertNotEqual(notes[target], '0')
        # Solving it all wins and records the time.
        self.run_app('--frames', '20', '--script', 'sudoku fill 1', '--press', 'SELECT')
        d = self.dump()
        self.assertEqual(d['sudoku']['won'], '1')
        self.assertEqual(d['stats']['sud1'][1], 1)

    def test_nonogram_by_touch_and_pad(self):
        self.run_app('--frames', '3', '--script', 'open nonogram; nonogram open 0')
        n = self.dump()['nonogram']
        gx, gy, cell, cols, rows, wx, wy = (int(v) for v in n['layout'].split(','))
        self.assertEqual((cols, rows), (5, 5))  # the heart fits whole
        # A drag along row 1 fills the line (RRRRR); it is right, so it counts as solved.
        y = gy + cell + cell // 2
        self.run_app('--frames', '20', '--drag', '%d,%d,%d,%d,10' % (gx + cell // 2, y, gx + 4 * cell + cell // 2, y))
        board = self.dump()['nonogram']['board']
        self.assertEqual(board[5:10], '11111')
        # The cross tool by touch, then a tap crosses a cell.
        self.run_app('--frames', '6', '--tap', '170,449', '--tap', '%d,%d' % (gx + cell // 2, gy + cell // 2))
        n = self.dump()['nonogram']
        self.assertEqual((n['cross'], n['board'][0]), ('1', '2'))
        # Undo by touch.
        self.run_app('--frames', '6', '--tap', '527,449')
        self.assertEqual(self.dump()['nonogram']['board'][0], '0')
        # Pad: A fills where the cursor is, held A with the D-pad paints a line.
        self.run_app('--frames', '20', '--press', 'X DOWN DOWN', '--hold', 'A,3')
        self.assertEqual(self.dump()['nonogram']['board'][10], '1')
        # The rest of the picture: solved, recorded, and the list shows it.
        self.run_app('--frames', '20', '--script', 'nonogram solve 5')
        n = self.dump()['nonogram']
        self.assertEqual((n['won'], n['solved']), ('1', '1'))
        self.run_app('--frames', '6', '--press', 'RIGHT A')
        self.assertEqual(self.dump()['nonogram']['list'], '1')

    def test_nonogram_window_moves(self):
        self.run_app('--frames', '3', '--script', 'open nonogram; nonogram open 30')
        n = self.dump()['nonogram']
        gx, gy, cell, cols, rows, wx, wy = (int(v) for v in n['layout'].split(','))
        self.assertLess(rows, 15)  # 15x15: a zoomed part
        # The pad's cursor pulls the window along.
        self.run_app('--frames', '30', '--press', ' '.join(['DOWN'] * 14))
        wy = int(self.dump()['nonogram']['layout'].split(',')[6])
        self.assertEqual(wy, 15 - rows)
        # Dragging the row clues down by four cells shows four rows higher up.
        self.run_app('--frames', '20', '--drag', '%d,%d,%d,%d,10' % (gx - 30, gy + 20, gx - 30, gy + 20 + 4 * cell))
        self.assertEqual(int(self.dump()['nonogram']['layout'].split(',')[6]), wy - 4)

    def test_mines_by_touch_and_pad(self):
        self.run_app('--frames', '3', '--seed', '7', '--script', 'open mines; mines new 0')
        m = self.dump()['mines']
        gx, gy, cell, cols, rows = (int(v) for v in m['geo'].split(','))
        self.assertEqual((cols, rows), (9, 9))
        # A tap opens an area (never a mine first).
        self.run_app('--frames', '20', '--tap', '%d,%d' % (gx + 4 * cell + 10, gy + 4 * cell + 10))
        field = self.dump()['mines']['field'].split(';')[1]
        opened = [i for i, c in enumerate(field) if (ord(c) - 97) % 4 == 1]
        self.assertGreater(len(opened), 1)
        self.assertTrue(all((ord(field[i]) - 97) // 4 == 0 for i in opened))
        # A long press flags a hidden cell.
        hidden = next(i for i, c in enumerate(field) if (ord(c) - 97) % 4 == 0)
        x, y = hidden % 9, hidden // 9
        self.run_app('--frames', '10', '--touch-hold', '%d,%d,40' % (gx + x * cell + 10, gy + y * cell + 10))
        self.assertEqual((ord(self.dump()['mines']['field'].split(';')[1][hidden]) - 97) % 4, 2)
        # Pad: X flags off again where the cursor is (moved there), A opens.
        cur = int(self.dump()['mines']['cursor'])
        presses = (
            ['DOWN' if y > cur // 9 else 'UP'] * abs(y - cur // 9) +
            ['RIGHT' if x > cur % 9 else 'LEFT'] * abs(x - cur % 9)
        )
        self.run_app('--frames', '20', '--press', ' '.join(presses + ['X']))
        self.assertEqual((ord(self.dump()['mines']['field'].split(';')[1][hidden]) - 97) % 4, 0)

    def test_mines_window_drag_and_boom(self):
        self.run_app('--frames', '3', '--seed', '8', '--script', 'open mines; mines new 2')
        m = self.dump()['mines']
        gx, gy, cell, cols, rows = (int(v) for v in m['geo'].split(','))
        self.assertLess(cols, 30)  # Expert: a zoomed window
        vx = int(m['view'].split(',')[0])
        self.run_app('--frames', '20', '--drag', '%d,%d,%d,%d,10' % (gx + 300, gy + 100, gx + 300 - 3 * cell, gy + 100))
        self.assertEqual(int(self.dump()['mines']['view'].split(',')[0]), vx + 3)
        self.run_app('--frames', '80', '--script', 'mines open 15 8; mines boom')
        d = self.dump()
        self.assertEqual(d['mines']['field'].split(';')[0].split(',')[5], '1')  # lost
        self.assertEqual(d['stats']['mines2'][:2], [1, 0])

    # ---- the hub, resume and state --------------------------------------------------------------------------------

    def test_hub_opens_games_by_pad_and_touch(self):
        self.run_app('--frames', '6', '--press', 'RIGHT A')
        self.assertEqual(self.dump()['mode'], '1')  # Sudoku
        self.run_app('--frames', '10', '--script', 'open hub', '--tap', '470,350')
        self.assertEqual(self.dump()['mode'], '3')  # Mines
        # The in-game menu's last row goes back to the hub.
        self.run_app('--frames', '10', '--press', 'START UP A')
        self.assertEqual(self.dump()['mode'], '-1')

    def test_resume_after_quit_and_sigterm(self):
        self.run_app('--frames', '3', '--seed', '12', '--script', 'open sudoku; sudoku new 2; sudoku select 0')
        s = self.dump()['sudoku']
        target = next(i for i in range(81) if s['given'][i] == '0')
        self.run_app('--frames', '6', '--script', 'sudoku select %d; sudoku solution' % target)
        first = self.dump()
        # A plain start and stop resumes the same game in the same place.
        self.run_app('--frames', '3')
        again = self.dump()
        self.assertEqual(again['mode'], '1')
        for key in ('given', 'value', 'notes', 'sel', 'mistakes'):
            self.assertEqual(again['sudoku'][key], first['sudoku'][key])
        # SIGTERM in the middle of a Solitaire game saves it, the hub offers to resume it and it comes back.
        process = subprocess.Popen(
            [str(HOST), '--seed', '5', '--script', 'open solitaire; solitaire new 1; solitaire draw'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        time.sleep(2.5)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=5), 0)
        d = self.dump()
        self.assertEqual(d['mode'], '0')
        self.assertEqual(len(self.piles(d['solitaire']['game'])[1][1]), 1)
        self.assertGreaterEqual(int(d['solitaire']['time']), 1)
        game = d['solitaire']['game']
        self.run_app('--frames', '3')
        self.assertEqual(self.dump()['solitaire']['game'], game)
        # Each game keeps its own place: Sudoku's board is still there too.
        self.assertEqual(self.dump()['sudoku']['value'], first['sudoku']['value'])

    def state(self):
        lines = (self.data / 'state.ini').read_text(encoding='utf-8').splitlines()
        return dict(l.split('=', 1) for l in lines if '=' in l and not l.startswith('#'))

    def test_a_nearly_won_solitaire_is_kept(self):
        # No card left in the columns, stock or waste but a few kings: still the same game after a restart.
        self.run_app('--frames', '3', '--seed', '7', '--script', 'open solitaire; solitaire new 1; solitaire finish')
        self.run_app('--frames', '30', '--script', 'solitaire move 6 1 2')
        game = self.dump()['solitaire']['game']
        self.run_app('--frames', '3', '--seed', '8')
        self.assertEqual(self.dump()['solitaire']['game'], game)

    def test_solitaire_after_a_win(self):
        won = (
            '--frames', '5', '--seed', '7', '--script',
            'open solitaire; solitaire new 1; solitaire finish; solitaire auto'
        )
        # Quit on the result card: the won game and its card come back, never the card over a new deal.
        self.run_app(*won, '--wait', '200', '--press', 'A', '--wait', '60')
        self.assertEqual(self.state()['sol.result'], '1')
        game = self.dump()['solitaire']['game']
        self.run_app('--frames', '5')
        self.assertEqual((self.dump()['solitaire']['game'], self.state()['sol.result']), (game, '1'))
        # New game from the card: nothing plays itself in the new deal.
        self.run_app(*won, '--wait', '200', '--press', 'A', '--wait', '60', '--press', 'A', '--wait', '100')
        self.assertEqual(self.dump()['solitaire']['won'], '0')
        self.assertEqual(sum(len(p[1]) for p in self.piles(self.dump()['solitaire']['game'])[2:6]), 0)
        self.assertEqual((self.dump()['solitaire']['undo'], self.state()['sol.result']), ('0', '0'))

    def test_leaving_a_result_card_starts_a_new_game(self):
        self.run_app('--frames', '20', '--script', 'open sudoku; sudoku new 1; sudoku fill 1', '--press', 'SELECT')
        self.assertEqual(self.dump()['sudoku']['won'], '1')
        self.run_app('--frames', '20', '--press', 'B', '--wait', '60')
        self.assertEqual(self.dump()['mode'], '-1')
        self.run_app('--frames', '20', '--script', 'open sudoku', '--wait', '60')
        self.assertEqual((self.dump()['sudoku']['won'], self.state()['sud.result']), ('0', '0'))

    def test_the_clock_is_real_time(self):
        process = subprocess.Popen(
            [str(HOST), '--seed', '7', '--script', 'open mines; mines new 0; mines open 0 0'],
            env=self.env,
            cwd=self.temp.name,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        started = time.monotonic()
        time.sleep(6)
        ran = time.monotonic() - started
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=30), 0)
        seconds = int(self.dump()['mines']['time'])
        self.assertGreaterEqual(seconds, 3)  # the start-up takes some of it
        self.assertLessEqual(seconds, ran + 1)

    def test_a_held_direction_repeats(self):
        self.run_app('--frames', '3', '--seed', '7', '--script', 'open mines; mines new 2')
        before = int(self.dump()['mines']['cursor'])
        self.run_app('--frames', '10', '--hold', 'RIGHT,80')
        self.assertGreater(int(self.dump()['mines']['cursor']) - before, 5)

    def test_a_uses_the_tool_that_is_lit(self):
        self.run_app('--frames', '3', '--seed', '7', '--script', 'open mines; mines new 0')
        cursor = int(self.dump()['mines']['cursor'])
        self.run_app('--frames', '10', '--press', 'Y A')
        m = self.dump()['mines']
        self.assertEqual((m['flagmode'], (ord(m['field'].split(';')[1][cursor]) - 97) % 4), ('1', 2))
        self.run_app('--frames', '3', '--script', 'open nonogram; nonogram open 0')
        self.run_app('--frames', '10', '--press', 'X A')
        n = self.dump()['nonogram']
        self.assertEqual((n['cross'], n['board'][0]), ('1', '2'))

    def test_undo_after_start_over_is_kept(self):
        self.run_app('--frames', '10', '--script', 'open nonogram; nonogram open 10', '--press', 'A RIGHT RIGHT A')
        board = self.dump()['nonogram']['board']
        self.assertIn('1', board)
        self.run_app('--frames', '10', '--press', 'START DOWN DOWN A', '--wait', '10')
        self.assertNotIn('1', self.dump()['nonogram']['board'])
        self.run_app('--frames', '10', '--press', 'Y SELECT')
        self.assertEqual(self.state()['nono.p10'].split(';')[0], board)

    def test_a_stroke_stays_in_sight(self):
        self.run_app('--frames', '3', '--script', 'open nonogram; nonogram open 30')
        gx, gy, cell, cols, rows, wx, wy = (int(v) for v in self.dump()['nonogram']['layout'].split(','))
        x, y = gx + 3 * cell + cell // 2, gy + 2 * cell + cell // 2
        self.run_app('--frames', '20', '--drag', '%d,%d,%d,478' % (x, y, x))
        board = self.dump()['nonogram']['board']
        filled = [i // 15 for i, c in enumerate(board) if c == '1']
        self.assertTrue(filled)
        self.assertLess(max(filled), wy + rows)

    def test_the_first_press_finds_a_cursor_out_of_sight(self):
        self.run_app('--frames', '3', '--seed', '7', '--script', 'open mines; mines new 2')
        m = self.dump()['mines']
        gx, gy, cell, cols, rows = (int(v) for v in m['geo'].split(','))
        cursor = int(m['cursor'])
        away = gx + 5 if cursor % 30 >= 15 else gx + (cols - 1) * cell
        back = gx + (cols - 1) * cell if cursor % 30 >= 15 else gx + 5
        for _ in range(3):  # drag the window as far from the cursor as it goes
            self.run_app('--frames', '20', '--drag', '%d,%d,%d,%d,10' % (away, gy + 40, back, gy + 40))
        m = self.dump()['mines']
        view = int(m['view'].split(',')[0])
        self.assertFalse(view <= cursor % 30 < view + cols)
        self.run_app('--frames', '10', '--press', 'A')
        after = self.dump()['mines']
        view = int(after['view'].split(',')[0])
        self.assertTrue(view <= cursor % 30 < view + cols)
        self.assertEqual((after['field'], after['cursor']), (m['field'], m['cursor']))

    def test_the_chosen_digit_is_carried(self):
        self.run_app('--frames', '3', '--seed', '7', '--script', 'open sudoku; sudoku new 1')
        self.run_app('--frames', '20', '--press', 'R R R')
        chosen = self.state()['sud.chosen']
        self.run_app('--frames', '20', '--press', 'LEFT LEFT LEFT LEFT UP UP UP')
        self.assertEqual(self.state()['sud.chosen'], chosen)

    def test_new_game_asks_first(self):
        for game, setup in (
            ('solitaire', 'solitaire new 1; solitaire draw'),
            ('sudoku', 'sudoku new 1; sudoku select 0; sudoku fill 40'), ('mines', 'mines new 0; mines open 4 4')
        ):
            with self.subTest(game=game):
                key = {'solitaire': 'game', 'sudoku': 'given', 'mines': 'field'}[game]
                self.run_app('--frames', '20', '--seed', '7', '--script', 'open %s; %s' % (game, setup))
                before = self.dump()[game][key]
                # A on the question keeps playing; the row under it starts the new game.
                self.run_app('--frames', '10', '--seed', '8', '--press', 'START DOWN A A')
                self.assertEqual(self.dump()[game][key], before)
                self.run_app('--frames', '10', '--seed', '8', '--press', 'START DOWN A DOWN A', '--wait', '60')
                self.assertNotEqual(self.dump()[game][key], before)

    def test_translations(self):
        locales = sorted(p.name for p in (ROOT / 'apps/puzzles/locales').glob('*.tsv'))
        wanted = sorted(p.name for p in (ROOT / 'assets/locales').glob('*-*.tsv'))
        self.assertEqual(locales, wanted)
        english = None
        for name in locales:
            rows = [
                l.split('\t') for l in (ROOT / 'apps/puzzles/locales' / name).read_text(encoding='utf-8').splitlines()
                if l and not l.startswith('#')
            ]
            self.assertTrue(all(len(r) == 2 and r[1].strip() for r in rows), name)
            keys = {r[0] for r in rows}
            english = english or keys
            self.assertEqual(keys, english, name)
        # Every string the code translates has an entry.
        import re
        source = ''.join(p.read_text() for p in (ROOT / 'apps/puzzles/src').glob('*.?pp'))
        used = set(re.findall(r'\btrf?\("((?:[^"\\]|\\.)*)"', source))
        self.assertFalse(used - english, used - english)
        # A translated run draws.
        self.env['RGDS_APPKIT_LANGUAGE'] = 'ja-JP'
        self.run_app('--frames', '4', '--script', 'open nonogram; nonogram open 0; nonogram solve 5')

    # ---- screenshots, CPU -----------------------------------------------------------------------------------------

    SCENES = (
        ('hub', ['--script', 'focus 2']),
        ('solitaire', ['--script', 'open solitaire; solitaire new 3; solitaire draw; solitaire draw']),
        ('solitaire-fly', ['--script', 'open solitaire; solitaire finish; solitaire auto', '--shot-step', '14']),
        ('solitaire-cascade', ['--script', 'open solitaire; solitaire finish; solitaire auto', '--shot-step', '170']),
        ('solitaire-menu', ['--script', 'open solitaire; solitaire menu']),
        (
            'sudoku', [
                '--script', 'open sudoku; sudoku new 3; sudoku select 30; sudoku pencil; sudoku put 2; '
                'sudoku put 7; sudoku pencil; sudoku select 31; sudoku solution'
            ]
        ),
        (
            'sudoku-shine',
            ['--script', 'open sudoku; sudoku new 1; sudoku fill 1', '--press', 'SELECT', '--shot-step', '22']
        ),
        ('nonogram-list', ['--script', 'open nonogram; nonogram open 3; nonogram solve 5; nonogram list']),
        ('nonogram', ['--script', 'open nonogram; nonogram open 31; nonogram solve 6']),
        ('nonogram-rise', ['--script', 'open nonogram; nonogram open 12; nonogram solve 3', '--shot-step', '12']),
        ('nonogram-solved', ['--script', 'open nonogram; nonogram open 18; nonogram solve 12']),
        ('mines', ['--script', 'open mines; mines new 1; mines open 8 8; mines flag 2 2', '--shot-step', '9']),
        ('mines-boom', ['--script', 'open mines; mines new 0; mines open 4 4; mines boom', '--shot-step', '5']),
    )

    def test_screenshots(self):
        keep = os.environ.get('PUZZLES_SHOTS')
        shots = Path(keep) if keep else self.root / 'shots'
        shots.mkdir(parents=True, exist_ok=True)
        for size in ((640, 480), (1024, 768)):
            for theme in ('light', 'dark'):
                self.env['RGDS_APPKIT_THEME'] = theme
                self.env['RGDS_PANEL_WIDTH'], self.env['RGDS_PANEL_HEIGHT'] = str(size[0]), str(size[1])
                for name, extra in self.SCENES:
                    with self.subTest(size=size, theme=theme, scene=name):
                        shutil.rmtree(self.data, ignore_errors=True)
                        prefix = shots / ('%s-%s-%d' % (name, theme, size[0]))
                        frames = '200' if 'cascade' in name else '120' if 'solved' in name else '60'
                        self.run_app('--frames', frames, '--seed', '17', *extra, '--shot', str(prefix))
                        for side in ('top', 'bottom'):
                            data = Path('%s-%s.png' % (prefix, side)).read_bytes()
                            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
                            self.assertEqual(struct.unpack('>II', data[16:24]), size)

    def test_idle_cpu(self):
        for script in ('open hub', 'open sudoku', 'open mines'):
            with self.subTest(script=script):
                before = resource.getrusage(resource.RUSAGE_CHILDREN)
                process = subprocess.Popen(
                    [str(HOST), '--seed', '3', '--script', script],
                    env=self.env,
                    cwd=self.temp.name,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL
                )
                time.sleep(3)
                self.assertIsNone(process.poll(), 'the app ended by itself')
                process.send_signal(signal.SIGTERM)
                self.assertEqual(process.wait(timeout=5), 0)
                after = resource.getrusage(resource.RUSAGE_CHILDREN)
                cpu = (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)
                # Start-up plus three seconds: idle sleeps (a game's clock wakes once a second).
                self.assertLess(cpu, 1.5)


@unittest.skipUnless(shutil.which('zig') and shutil.which('sdl2-config'), 'zig is needed for the device build')
class PuzzlesPackage(unittest.TestCase):
    def test_device_zip(self):
        build('device')
        with zipfile.ZipFile(ZIP) as archive:
            # its translations (locales/<lang>.tsv) ride along; the rest is exactly the app
            names = sorted(n for n in archive.namelist() if not n.startswith('puzzles/locales/'))
            self.assertEqual(names, ['puzzles/app.ini', 'puzzles/icon.png', 'puzzles/puzzles'])
            self.assertEqual(len([n for n in archive.namelist() if n.startswith('puzzles/locales/')]), 23)
            self.assertTrue((archive.getinfo('puzzles/puzzles').external_attr >> 16) & 0o111)
            self.assertEqual(archive.read('puzzles/puzzles')[:4], b'\x7fELF')
        with tempfile.TemporaryDirectory() as root:
            install = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'install',
                 str(ZIP), '--root', root],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(install.returncode, 0, install.stderr)
            check = subprocess.run(
                [sys.executable, 'runtime/apps.py', 'check',
                 str(Path(root) / 'puzzles')],
                cwd=ROOT,
                capture_output=True,
                text=True
            )
            self.assertEqual(check.returncode, 0, check.stdout)
            fields = dict(
                line.split('=', 1) for line in (Path(root) / 'puzzles/app.ini').read_text().splitlines() if '=' in line
            )
            self.assertEqual(fields['screens'], 'both')
            self.assertEqual(fields['name'], 'Puzzle pack')
            self.assertEqual(fields['category'], 'play')
            self.assertEqual(fields['rating'], 'PEGI 3')
            self.assertEqual(fields['network'], '0')


if __name__ == '__main__':
    unittest.main()
