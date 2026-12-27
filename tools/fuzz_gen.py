"""Random J73 programs about values and their layout, for tools/fuzz.py.

A program declares items and tables of random types: integers of 1 to 63 bits, fixed and floating
values, bit and character strings; ordinary tables with every packing, tight, parallel and
specified tables, whose items may share bits. Its statements compute with them, and the program
prints all of its data several times.

Every formula is built together with bounds of its value, and is reduced where it could leave the
range of its type; so most programs run to their end. A few assignments are left unchecked: such
a program may stop with a run-time error, which is then a part of the comparison.
"""
import random

BIG = 2 ** 63 - 1


class Item:
    """A variable: its text (with @ for the index of a table), type, and the table it is in."""

    def __init__(self, text, kind, size, frac=0, table=None):
        self.text, self.kind, self.size, self.frac, self.table = text, kind, size, frac, table

    def type_text(self):
        if self.kind in "SUBC":
            return "%s %d" % (self.kind, self.size)
        if self.kind == "F":
            return "F %d" % self.size
        return "A %d,%d" % (self.size, self.frac)

    def bits(self):
        """The bits of the value, with the sign."""
        return {"S": self.size + 1, "U": self.size, "B": self.size, "C": 8 * self.size,
                "F": 32 if self.size <= 24 else 64, "A": self.size + self.frac + 1}[self.kind]


class Table:
    def __init__(self, name, lo, hi, reach=0):
        self.name, self.lo, self.hi, self.items, self.shared = name, lo, hi, [], False
        self.last = hi - reach      # with items that reach into later entries, the last index used


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.items = []
        self.tables = []
        self.twins = []
        self.decls = []
        self.loops = []
        self.wild = self.r.random() < 0.15
        self.count = 0
        self.constant = False       # in the formula of a constant, which cannot use REP

    def chance(self, p):
        return self.r.random() < p

    # ------------------------------------------------------------ declarations

    def new_type(self, kinds, text, table=None, limit=64):
        r = self.r
        kind = r.choice(kinds)
        if kind == "S":
            return Item(text, "S", r.choice([1, 3, 7, 8, 15, 16, 31, 32, 33, 47, 62, 63, r.randint(1, 63)]), 0, table)
        if kind == "U":
            return Item(text, "U", r.choice([1, 2, 8, 9, 16, 31, 32, 33, 63, r.randint(1, 63)]), 0, table)
        if kind == "B":
            return Item(text, "B", r.choice([1, 1, 2, 7, 8, 16, 31, 32, 33, 63, 64, r.randint(1, 64)]), 0, table)
        if kind == "C":
            return Item(text, "C", r.randint(1, 8 if limit <= 64 else 13), 0, table)
        if kind == "F":
            return Item(text, "F", r.choice([24, 53]), 0, table)
        scale = r.randint(0, 20)
        return Item(text, "A", scale, r.randint(1, 30), table)

    def declare(self):
        r = self.r
        for i in range(r.randint(6, 11)):
            v = self.new_type("SSSUUBBCFAA", "V%d" % i, limit=200)
            self.items.append(v)
            self.decls.append("ITEM %s %s;" % (v.text, v.type_text()))
        for t in range(r.randint(2, 4)):
            self.table("T%d" % t)

    def constants(self):
        """Constants whose values are formulas of earlier constants, computed at compile time."""
        r = self.r
        self.constant = True
        for i in range(r.randint(3, 8)):
            v = self.new_type("SSUBFFAAA", "K%d" % i)
            value = self.value_for(v, 2) if i > 1 else self.start_value(v)
            self.decls.append("CONSTANT ITEM %s %s = %s;" % (v.text, v.type_text(), value))
            self.items.append(v)
        found, self.items = self.items, []
        self.constant = False
        return found

    def wide(self):
        """Quotients of fixed values with 62 bits, at compile time and at run time. Returns the
        statements; the results are shown as bits."""
        r = self.r
        out = []
        for i in range(r.randint(1, 3)):
            scale = r.randint(-40, 40)
            t = "A %d,%d" % (scale, 62 - scale)
            k, m = r.randint(2, 15), r.randint(2, 15)
            mode = r.choice(["A", "A,R", "A,T", "A,Z"]) + t[1:]
            q = r.uniform(-0.99, 0.99) * 2.0 ** scale / max(k, m)
            self.decls += ["CONSTANT ITEM WK%d %s = %.17E;" % (i, t, q),
                           "CONSTANT ITEM WP%d %s = WK%d * %d;" % (i, t, i, k),
                           "CONSTANT ITEM WD%d A 4,%d = %d.0;" % (i, r.randint(0, 20), m),
                           "CONSTANT ITEM WA%d %s = WP%d / %s;" % (i, t, i, self.num(r.choice([k, k, -k, m]))),
                           "CONSTANT ITEM WB%d %s = (* %s *)(WP%d / WD%d);" % (i, t, mode, i, i),
                           "ITEM WV%d %s;" % (i, t), "ITEM WW%d %s;" % (i, t)]
            show = "PUTB(SYSOUT, (* B 64 *)(REP(WW%d)), 4, 0); ENDREC(SYSOUT);" % i
            for value in ("WA%d" % i, "WB%d" % i, "WV%d / %d" % (i, k), "WV%d / (%d)" % (i, -m),
                          "(* %s *)(WV%d / WD%d)" % (mode, i, i), "(* %s *)((-WV%d) / WD%d)" % (mode, i, i)):
                out += ["WV%d = WP%d;" % (i, i), "WW%d = %s;" % (i, value), show]
        return out

    def table(self, name):
        r = self.r
        lo = r.choice([0, 0, 1, -2])
        n = r.randint(3, 9)
        form = r.choice(["ordinary", "ordinary", "packed", "tight", "tight", "parallel", "words", "variable"])
        if form == "variable":
            n += 3
        t = Table(name, lo, lo + n - 1)
        heading = "TABLE %s (%d:%d)" % (name, lo, lo + n - 1)
        texts = []
        if form in ("ordinary", "packed", "parallel"):
            if form == "parallel":
                heading += " PARALLEL"
            packing = " " + r.choice("NMD") if form == "packed" else ""
            for i in range(r.randint(1, 5)):
                v = self.new_type("SSUUBBCFA", "%sI%d(@)" % (name, i), t)
                if form == "parallel" and v.bits() > 64:
                    continue
                own = " " + r.choice("NMD") if form == "packed" and self.chance(0.4) else ""
                t.items.append(v)
                texts.append("ITEM %sI%d %s%s;" % (name, i, v.type_text(), own))
            heading += packing
        elif form == "tight":
            width = r.choice([4, 8, 8, 16, 16, 32, r.randint(3, 32)])
            left = width
            for i in range(r.randint(1, 4)):
                v = self.new_type("SSUUBB", "%sI%d(@)" % (name, i), t)
                v.size = r.randint(1, max(1, min(left, width) - 1))
                if v.bits() > left:
                    break
                left -= v.bits()
                t.items.append(v)
                texts.append("ITEM %sI%d %s;" % (name, i, v.type_text()))
            heading += " T %d" % width
        else:
            words = r.randint(1, 3)
            heading += " W %d" % words if form == "words" else " V"
            used = []
            t.shared = self.chance(0.6)
            t.last = t.hi - (words - 1 if form == "variable" else 0)
            for i in range(r.randint(2, 6)):
                v = self.new_type("SSUUBBCA" if t.shared else "SSUUBBCFA", "%sI%d(@)" % (name, i), t)
                if v.kind == "A":
                    v.size, v.frac = r.randint(0, 12), r.randint(1, 20)
                if v.bits() > 64:
                    continue
                word = r.randrange(words)
                bit = r.randint(0, 64 - v.bits())
                if v.kind == "C":
                    bit -= bit % 8
                # in a table with variable-length entries a word belongs to several entries
                place = 0 if form == "variable" else word
                if not t.shared and any(place == w and bit < b + n2 and b < bit + v.bits() for w, b, n2 in used):
                    continue
                used.append((place, bit, v.bits()))
                t.items.append(v)
                texts.append("ITEM %sI%d %s POS (%d, %d);" % (name, i, v.type_text(), bit, word))
        if not t.items:
            return
        self.tables.append(t)
        self.items += t.items
        body = ["  BEGIN"] + ["  " + x for x in texts] + ["  END"]
        self.decls += [heading + ";"] + body
        if self.chance(0.3):
            self.decls += [heading.replace("TABLE " + name, "TABLE X" + name, 1) + ";"]
            self.decls += [x.replace("ITEM " + name, "ITEM X" + name) for x in body]
            self.twins.append(t)
        if self.chance(0.25):
            self.decls.append("ITEM P%s P;" % name)
            t.pointer = True
        else:
            t.pointer = False

    # ------------------------------------------------------------ variables

    def index(self, t):
        r = self.r
        fitting = [l for l in self.loops if l[1] >= t.lo and l[2] <= t.last]
        if fitting and self.chance(0.7):
            return r.choice(fitting)[0]
        if self.chance(0.7):
            return str(r.randint(t.lo, t.last))
        e = self.integer(1)[0]
        n = t.last - t.lo + 1
        return "ABS((%s) MOD %d) + %s" % (e, n, self.num(t.lo))

    def use(self, v):
        return v.text if v.table is None else v.text.replace("@", self.index(v.table))

    def some(self, kinds):
        found = [v for v in self.items if v.kind in kinds]
        return self.r.choice(found) if found else None

    @staticmethod
    def num(v):
        return "(%d)" % v if v < 0 else str(v)

    # ------------------------------------------------------------ integers: (text, lowest, highest, size)
    #
    # The size is that of the type: a formula of operands of up to 31 bits is of type S 31, any
    # other one of type S 63 (5.1.1).

    def reduced(self, e, limit):
        """The formula with its absolute value kept to at most `limit`."""
        text, lo, hi, size = e
        if -limit <= lo and hi <= limit:
            return e
        m = min(BIG, limit + 1)
        return "((%s) MOD %d)" % (text, m), (0 if lo >= 0 else -(m - 1)), (0 if hi <= 0 else m - 1), \
            self.wider(size, m.bit_length())

    @staticmethod
    def wider(*sizes):
        return 31 if max(sizes) <= 31 else 63

    def operands(self, depth, ka=62, kb=62):
        """Two operands of at most 2**ka and 2**kb, or of 16 bits less each for a formula S 31."""
        a, b = self.integer(depth), self.integer(depth)
        if a[3] <= 31 and b[3] <= 31:
            ka, kb = (30, 30) if ka == kb else (ka // 2, 30 - ka // 2)
        return self.reduced(a, 2 ** ka - 1), self.reduced(b, 2 ** kb - 1)

    def whole(self, depth):
        """An operand without the lowest value of its type, which has no positive counterpart."""
        e = self.integer(depth)
        return self.reduced(e, 2 ** self.wider(e[3]) - 1)

    def literal(self):
        r = self.r
        k = r.choice([1, 3, 7, 8, 15, 16, 31, 32, 48, 62, 63])
        v = r.choice([r.randint(0, 9), 2 ** k - 1, min(BIG, 2 ** k), r.randint(0, 2 ** k - 1)])
        if self.chance(0.3):
            v = -v
        return self.num(v), v, v, (abs(v).bit_length() if v >= 0 else self.wider(abs(v).bit_length()))

    def integer(self, depth):
        r = self.r
        if depth <= 0 or self.chance(0.2):
            v = self.some("SU")
            if v is None or self.chance(0.3):
                return self.literal()
            return self.use(v), -(2 ** v.size) if v.kind == "S" else 0, 2 ** v.size - 1, v.size
        op = r.choice(["+", "-", "*", "/", "MOD", "neg", "abs", "sgn", "conv", "bits", "float", "fixed", "pow", "+", "*"])
        if op in ("+", "-"):
            a, b = self.operands(depth - 1)
            size = self.wider(a[3], b[3])
            if op == "+":
                return "(%s + %s)" % (a[0], b[0]), a[1] + b[1], a[2] + b[2], size
            return "(%s - %s)" % (a[0], b[0]), a[1] - b[2], a[2] - b[1], size
        if op == "*":
            k = r.choice([4, 10, 20, 30, 32, 40, 50, 58])
            a, b = self.operands(depth - 1, k, 62 - k)
            ends = [x * y for x in a[1:3] for y in b[1:3]]
            return "(%s * %s)" % (a[0], b[0]), min(ends), max(ends), self.wider(a[3], b[3])
        if op in ("/", "MOD"):
            a = self.whole(depth - 1)
            if self.chance(0.5):
                d = r.choice([1, 2, 3, 7, 8, 10, 16, 1000, 2 ** 31, 2 ** 32, BIG, r.randint(1, 10 ** 6)])
                b = (self.num(-d) if self.chance(0.3) else str(d)), d, self.wider(d.bit_length())
            else:
                e = self.integer(depth - 1)
                e = self.reduced(e, 2 ** r.randint(3, 29 if e[3] <= 31 else 60))
                b = "(ABS(%s) + 1)" % e[0], max(-e[1], e[2]) + 1, self.wider(e[3])
            bound = max(-a[1], a[2])
            if op == "MOD":
                bound = min(bound, b[1] - 1)
            return "(%s %s %s)" % (a[0], op, b[0]), -bound, bound, self.wider(a[3], b[2])
        if op == "neg":
            a = self.whole(depth - 1)
            return "(-%s)" % a[0], -a[2], -a[1], self.wider(a[3])
        if op == "abs":
            a = self.whole(depth - 1)
            return "ABS(%s)" % a[0], 0, max(-a[1], a[2]), a[3]
        if op == "sgn":
            return "SGN(%s)" % self.integer(depth - 1)[0], -1, 1, 1
        if op == "pow":
            a = self.reduced(self.integer(depth - 1), 7)
            k = r.randint(0, 5)
            return "(%s ** %d)" % (a[0], k), -(7 ** 5), 7 ** 5, self.wider(a[3])
        if op == "conv":
            k = r.randint(2, 63)
            if self.chance(0.5):
                a = self.reduced(self.integer(depth - 1), 2 ** k - 1)
                return "(* S %d *)(%s)" % (k, a[0]), a[1], a[2], k
            a = self.reduced(self.integer(depth - 1), 2 ** k - 1)
            return "(* U %d *)(ABS(%s))" % (k, a[0]), 0, max(-a[1], a[2]), k
        if op == "bits":
            b, n = self.bitstring(depth - 1)
            if n <= 63 and self.chance(0.6):
                k = r.randint(n, 63)
                return "(* U %d *)(%s)" % (k, b), 0, 2 ** n - 1, k
            k = max(1, n - 1)
            return "(* S %d *)(%s)" % (k, b), -(2 ** k), 2 ** k - 1, k
        if op == "float":
            f = self.floating(depth - 1, 1e6)
            mode = r.choice(["S", "S,R", "S,T"])
            k = r.randint(22, 63)
            return "(* %s %d *)(%s)" % (mode, k, f[0]), -(10 ** 6) - 1, 10 ** 6 + 1, k
        x = self.fixed(depth - 1)
        mode = r.choice(["S", "S,R", "S,T"])
        k = r.randint(x[1] + 1, 63)
        return "(* %s %d *)(%s)" % (mode, k, x[0]), -(2 ** x[1]) - 1, 2 ** x[1] + 1, k

    # ------------------------------------------------------------ floating: (text, bound, precision)

    def floating(self, depth, limit):
        r = self.r
        e = self.floating_any(depth)
        if e[1] <= limit:
            return e
        return "(%s / %s)" % (e[0], "%.1f" % (e[1] / limit * 1.01 + 1)), limit, e[2]

    def floating_any(self, depth):
        r = self.r
        v = self.some("F")
        if v is not None and (depth <= 0 or self.chance(0.3)):
            return self.use(v), 1e6, v.size
        if depth <= 0:
            return "(* F 53 *)(%s)" % r.choice(["0.1", "3.0", "1.5E3", "0.333333333333", "1234.5678"]), 1.6e3, 53
        op = r.choice("++-**/ifc")
        if op in "+-":
            a, b = self.floating_any(depth - 1), self.floating_any(depth - 1)
            return "(%s %s %s)" % (a[0], op, b[0]), a[1] + b[1], max(a[2], b[2])
        if op == "*":
            a, b = self.floating(depth - 1, 1e9), self.floating(depth - 1, 1e9)
            return "(%s * %s)" % (a[0], b[0]), a[1] * b[1], max(a[2], b[2])
        if op == "/":
            a, b = self.floating_any(depth - 1), self.floating_any(depth - 1)
            return "(%s / (ABS(%s) + 1.0))" % (a[0], b[0]), a[1], max(a[2], b[2])
        p = r.choice([24, 53])
        mode = r.choice(["F", "F", "F,R", "F,T"])
        if op == "i":
            a = self.integer(depth - 1)
            return "(* %s %d *)(%s)" % (mode, p, a[0]), 1.0 * max(1, -a[1], a[2]) * 1.01, p
        if op == "f":
            x = self.fixed(depth - 1)
            return "(* %s %d *)(%s)" % (mode, p, x[0]), 2.0 ** x[1] * 1.01, p
        a = self.floating_any(depth - 1)
        return "(* %s %d *)(%s)" % (mode, p, a[0]), a[1] * 1.01, p

    # ------------------------------------------------------------ fixed: (text, scale, fraction)

    def fixed(self, depth):
        r = self.r
        v = self.some("A")
        if v is not None and (depth <= 0 or self.chance(0.4)):
            return self.use(v), v.size, v.frac
        if depth <= 0:
            s, f = r.randint(4, 15), r.randint(1, 20)
            return "(* A %d,%d *)(%s)" % (s, f, r.choice(["0.1", "3.75", "15.49", "7.0"])), s, f
        op = r.choice(["add", "times", "over", "neg", "conv", "conv", "int", "float", "product", "quotient"])
        mode = r.choice(["A", "A,R", "A,T"])
        if op == "int":
            s, f = r.randint(3, 25), r.randint(0, 25)
            a = self.reduced(self.integer(depth - 1), 2 ** s - 1)
            return "(* %s %d,%d *)(%s)" % (mode, s, f, a[0]), s, f
        if op == "float":
            s, f = r.randint(6, 22), r.randint(0, 25)
            a = self.floating(depth - 1, 2.0 ** (s - 1))
            return "(* %s %d,%d *)(%s)" % (mode, s, f, a[0]), s, f
        x = self.fixed(depth - 1)
        if op == "times" and x[1] <= 26 and self.chance(0.5):
            return "((* A %d,%d *)(%s) * %s)" % (x[1] + 4, x[2], x[0], self.num(r.randint(-15, 15))), x[1] + 4, x[2]
        if op == "neg":
            return "(-%s)" % x[0], x[1], x[2]
        if op == "over":
            return "(%s / %d)" % (x[0], r.randint(1, 100)), x[1], x[2]
        if op == "times":
            k = r.randint(2, 50)
            return "((%s / %d) * %s)" % (x[0], k, self.num(r.randint(-k + 1, k - 1))), x[1], x[2]
        s, f = min(30, x[1] + r.randint(1, 5)), r.randint(0, 28)
        if op == "conv" or s <= x[1]:
            return "(* %s %d,%d *)(%s)" % (mode, max(s, x[1]), f, x[0]), max(s, x[1]), f
        y = self.fixed(depth - 1)
        if op == "add":
            s = max(x[1], y[1])
            if s > 30:
                return x
            return "((* A %d,%d *)(%s) %s (* A %d,%d *)(%s))" % (s + 1, x[2], x[0], r.choice("+-"), s + 1, y[2], y[0]), \
                s + 1, max(x[2], y[2])
        if op == "product":
            if x[1] + y[1] > 30:
                return x
            if x[1] + x[2] + y[1] + y[2] <= 62 and self.chance(0.6):
                return "(%s * %s)" % (x[0], y[0]), x[1] + y[1], x[2] + y[2]
            return "(* %s %d,%d *)(%s * %s)" % (mode, x[1] + y[1] + 1, f, x[0], y[0]), x[1] + y[1] + 1, f
        a = self.reduced(self.integer(0), 6)
        return "(* %s %d,%d *)(%s / (* A 3,5 *)(ABS(%s) + 1))" % (mode, s, f, x[0], a[0]), s, f

    # ------------------------------------------------------------ bits: (text, size)

    def bitstring(self, depth):
        r = self.r
        v = self.some("B")
        if v is not None and (depth <= 0 or self.chance(0.3)):
            return self.use(v), v.size
        if depth <= 0:
            n = r.randint(1, 16)
            return "4B'%0*X'" % (n, r.getrandbits(4 * n)), 4 * n
        op = r.choice(["logic", "logic", "not", "shift", "shift", "bit", "bit", "conv", "of", "rel", "rep"])
        if op == "logic":
            a, b = self.bitstring(depth - 1), self.bitstring(depth - 1)
            return "(%s %s %s)" % (a[0], r.choice(["AND", "OR", "XOR", "EQV"]), b[0]), max(a[1], b[1])
        if op == "rel":
            return "(%s)" % self.relation(depth - 1), 1
        if op == "rep" and not self.constant:
            v = self.some("SUBFA")
            if v is not None:
                n = r.randint(1, 64)
                return "(* B %d *)(REP(%s))" % (n, self.use(v)), n
        if op == "of":
            n = r.randint(1, 64)
            k = r.randrange(4)
            if k == 0:
                v = self.some("C")
                if v is not None:
                    return "(* B %d *)(%s)" % (min(n, 64), self.use(v)), n
            if k == 1:
                v = self.some("F")
                if v is not None:
                    return "(* B %d *)(%s)" % (n, self.use(v)), n
            if k == 2:
                return "(* B %d *)(%s)" % (n, self.fixed(depth - 1)[0]), n
            return "(* B %d *)(%s)" % (n, self.integer(depth - 1)[0]), n
        b, n = self.bitstring(depth - 1)
        if op == "not":
            return "(NOT %s)" % b, n
        if op == "shift":
            if self.chance(0.6):
                k = str(r.randint(0, n))
            else:
                k = "ABS((%s) MOD %d)" % (self.integer(0)[0], n + 1)
            return "%s(%s, %s)" % (r.choice(["SHIFTL", "SHIFTR"]), b, k), n
        if op == "bit":
            size = r.randint(1, n)
            return "BIT(%s, %s, %d)" % (b, self.position(n - size), size), n
        k = r.randint(1, 64)
        return "(* B %d *)(%s)" % (k, b), k

    def position(self, last):
        if self.chance(0.6) or last == 0:
            return str(self.r.randint(0, last))
        return "ABS((%s) MOD %d)" % (self.integer(0)[0], last + 1)

    def relation(self, depth):
        r = self.r
        op = r.choice(["=", "<>", "<", ">", "<=", ">="])
        k = r.randrange(5)
        if k <= 1:
            return "%s %s %s" % (self.integer(depth)[0], op, self.integer(depth)[0])
        if k == 2:
            return "%s %s %s" % (self.bitstring(depth)[0], r.choice(["=", "<>"]), self.bitstring(depth)[0])
        if k == 3:
            return "%s %s %s" % (self.floating_any(depth)[0], op, self.floating_any(depth)[0])
        return "%s %s %s" % (self.chars(depth), op, self.chars(depth))

    # ------------------------------------------------------------ characters

    def chars(self, depth):
        r = self.r
        v = self.some("C")
        if v is None or (depth <= 0 and self.chance(0.4)):
            return "'%s'" % "".join(r.choice("ABCxyz 019*") for _ in range(r.randint(1, 9)))
        if depth > 0 and self.chance(0.4) and v.size > 1:
            n = r.randint(1, v.size)
            return "BYTE(%s, %s, %d)" % (self.use(v), self.position(v.size - n), n)
        if depth > 0 and self.chance(0.3):
            return "(* C %d *)(%s)" % (r.randint(1, 12), self.chars(depth - 1))
        return self.use(v)

    # ------------------------------------------------------------ statements

    def value_for(self, v, depth):
        r = self.r
        if v.kind in "SU":
            limit = 2 ** v.size - 1
            e = self.integer(depth)
            if self.wild and self.chance(0.02):
                return e[0]
            e = self.reduced(e, limit)
            return e[0] if v.kind == "S" or e[1] >= 0 else "ABS(%s)" % e[0]
        if v.kind == "B":
            return self.bitstring(depth)[0]
        if v.kind == "C":
            return self.chars(depth)
        if v.kind == "F":
            e = self.floating(depth, 0.9e6)
            if v.size < 53 and e[2] > v.size:
                return "(* %s %d *)(%s)" % (r.choice(["F", "F,R", "F,T"]), v.size, e[0])
            return e[0]
        e = self.fixed(depth)
        if e[1] <= v.size and e[2] <= v.frac:
            return e[0]
        shift = max(0, e[1] - v.size)
        text = e[0]
        if shift and self.chance(0.5):
            text = "%s / %d" % (e[0], 2 ** shift + 1)
        elif shift:
            # a factor below 2 ** -shift
            text = "%s * (* A 0,30 *)(%.9f)" % (e[0], 0.4999 / 2 ** (shift - 1) if shift < 24 else 0.0)
        return "(* %s %d,%d *)(%s)" % (r.choice(["A", "A,T", "A,T", "A,R"]), v.size, v.frac, text)

    def assign(self, depth):
        r = self.r
        v = r.choice(self.items)
        if v.kind == "B" and v.size > 1 and self.chance(0.3):
            n = r.randint(1, v.size)
            return "BIT(%s, %s, %d) = %s;" % (self.use(v), self.position(v.size - n), n, self.bitstring(depth)[0])
        if v.kind == "C" and v.size > 1 and self.chance(0.4):
            n = r.randint(1, v.size)
            return "BYTE(%s, %s, %d) = %s;" % (self.use(v), self.position(v.size - n), n, self.chars(depth))
        if v.kind == "S" and v.table is None and self.chance(0.08):
            return "REP(%s) = (* B 64 *)((* S 63 *)(%s));" % (
                self.use(v), self.reduced(self.integer(depth), 2 ** v.size - 1)[0])
        return "%s = %s;" % (self.use(v), self.value_for(v, depth))

    def statement(self, depth):
        r = self.r
        k = r.random()
        if depth > 0 and k < 0.15:
            return ["IF %s;" % self.relation(1)] + self.group(depth) + \
                (["ELSE"] + self.group(depth) if self.chance(0.5) else [])
        if depth > 0 and k < 0.35 and len(self.loops) < 3 and self.tables:
            t = r.choice(self.tables)
            letter = "IJK"[len(self.loops)]
            if self.chance(0.7):
                head = "FOR %s : %d BY 1 WHILE %s <= %d;" % (letter, t.lo, letter, t.last)
            else:
                head = "FOR %s : %d BY -1 WHILE %s >= %d;" % (letter, t.last, letter, t.lo)
            self.loops.append((letter, t.lo, t.last))
            body = self.group(depth)
            self.loops.pop()
            return [head] + body
        if k < 0.42 and self.twins:
            t = r.choice(self.twins)
            return ["%s = %s;" % (("X" + t.name, t.name) if self.chance(0.5) else (t.name, "X" + t.name))]
        return [self.assign(r.randint(1, 3))]

    def group(self, depth):
        out = ["  BEGIN"]
        for _ in range(self.r.randint(1, 3)):
            out += ["  " + x for x in self.statement(depth - 1)]
        return out + ["  END"]

    def show(self, v, text):
        if v.kind in "SU":
            return "PUTI(SYSOUT, %s, 21);" % text
        if v.kind == "B" or v.table is not None and v.table.shared and v.kind in "C":
            n = v.bits()
            if v.kind == "C":
                text = "(* B %d *)(%s)" % (n, text)
            return "PUTX(SYSOUT, 1); PUTB(SYSOUT, %s, 1, %d);" % (text, n)
        if v.kind == "C":
            return "PUTX(SYSOUT, 1); PUTA(SYSOUT, %s, %d);" % (text, v.size)
        if v.kind == "F":
            return "PUTE(SYSOUT, %s, 26, 16);" % text
        return "PUTF(SYSOUT, (* F 53 *)(%s), 30, 18);" % text

    def program(self):
        r = self.r
        constants = self.constants()
        body = self.wide()
        for v in constants:
            body += [self.show(v, v.text), "ENDREC(SYSOUT);"]
        self.declare()
        for t in self.tables:
            if t.pointer:
                body.append("P%s = LOC(%s);" % (t.name, t.name))
        # items that share no bits get a value first
        for v in self.items:
            if v.table is None:
                body.append("%s = %s;" % (v.text, self.start_value(v)))
        for t in self.tables:
            if not t.shared:
                body.append("FOR I : %d BY 1 WHILE I <= %d;" % (t.lo, t.last))
                body.append("  BEGIN")
                for v in t.items:
                    body.append("  %s = %s;" % (v.text.replace("@", "I"), self.start_value(v)))
                body.append("  END")
        for _ in range(r.randint(2, 4)):
            for _ in range(r.randint(4, 9)):
                body += self.statement(2)
            body.append("DUMP;")
        dump = []
        for v in self.items:
            if v.table is None:
                dump += [self.show(v, v.text), "ENDREC(SYSOUT);"]
        for t in self.tables:
            dump += ["FOR I : %d BY 1 WHILE I <= %d;" % (t.lo, t.last), "  BEGIN"]
            for v in t.items:
                dump.append("  " + self.show(v, v.text.replace("@", "I")))
            dump += ["  ENDREC(SYSOUT);", "  END"]
        lines = ["START !COMPOOL ('J73IO');", "PROGRAM VALUES;", "BEGIN"]
        lines += ["  " + x for x in self.decls + body]
        lines += ["  PROC DUMP;", "    BEGIN"] + ["    " + x for x in dump] + ["    END", "END", "TERM"]
        return "\n".join(lines) + "\n"

    def start_value(self, v):
        r = self.r
        if v.kind == "S":
            return str(r.randint(-(2 ** v.size) + 1, 2 ** v.size - 1))
        if v.kind == "U":
            return str(r.randint(0, 2 ** v.size - 1))
        if v.kind == "B":
            return "4B'%X'" % r.getrandbits(v.size)
        if v.kind == "C":
            return "'%s'" % "".join(r.choice("ABCxyz 019*") for _ in range(v.size))
        if v.kind == "F":
            return "%.3f" % r.uniform(-900, 900)
        return "%.4f" % (r.uniform(-0.45, 0.45) * 2 ** v.size)


def generate(seed):
    return Gen(seed).program()


if __name__ == "__main__":
    import sys
    sys.stdout.write(generate(int(sys.argv[1])))
