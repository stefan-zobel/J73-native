"""Random J73 formulas together with their values, for tools/exact.py.

The values are computed here with exact fractions, from the rules of MIL-STD-1589C (5.1, 5.2, 5.3,
6.3, 7.0, 8.3) alone. Nothing is taken from an implementation, so an error that J73-jvm and
J73-native have in common is found. Where the standard leaves a choice, the documented one of
J73-jvm (docs/interpretations.md) applies: conversions without an attribute truncate toward minus
infinity, R rounds halves away from zero, floating results are rounded to nearest (ties to even),
or truncated toward minus infinity in the formats of MIL-STD-1750A.

Every program holds some cases. A case prints one line. The last case of a program may violate a
constraint; the program must then stop there.
"""
import random
from decimal import Decimal, localcontext
from fractions import Fraction
from math import floor

PROFILES = {
    "j73-64": dict(word=64, levels=(31, 63), floats=(24, 53), ieee=True, digits=17),
    "j73-32": dict(word=32, levels=(31, 63), floats=(24, 53), ieee=True, digits=17),
    "mil1750a": dict(word=16, levels=(15, 31), floats=(23, 39), ieee=False, digits=12),
    "pm16": dict(word=16, levels=(15, 31), floats=(23, 39), ieee=False, digits=12),
}


# A floating literal brought to a type without an attribute: J73-jvm rounds it to nearest (N), though
# 2.1.1.2 speaks of truncation (T).
FLOAT_LITERAL = "N"


class Bad(Exception):
    """The formula violates a constraint: the program must stop."""


class Skip(Exception):
    """The standard does not determine the result, or the formula is not legal: not used."""


def power2(n):
    return Fraction(2) ** n


def to_integer(v, mode):
    """The integer for a value by the attribute R, T or Z; N is to nearest, ties to even."""
    v = Fraction(v)
    if mode == "Z":
        return -floor(-v) if v < 0 else floor(v)
    if mode == "R":
        return -floor(-v + Fraction(1, 2)) if v < 0 else floor(v + Fraction(1, 2))
    if mode == "N":
        return round(v)
    return floor(v)


def exponent(v):
    """The e with 2**(e-1) <= v < 2**e, for v > 0."""
    e = v.numerator.bit_length() - v.denominator.bit_length()
    while v >= power2(e):
        e += 1
    while v < power2(e - 1):
        e -= 1
    return e


class Machine:
    def __init__(self, name):
        self.__dict__.update(PROFILES[name])
        self.name = name
        self.maxint = self.levels[1]

    def impl(self, n):
        return self.levels[0] if n <= self.levels[0] else self.levels[1]

    def digits_of(self, p):
        return self.floats[0] if p <= self.floats[0] else self.floats[1]

    def round_float(self, v, p, mode):
        """The value with the implemented precision of F p; the exponent has no limit."""
        if v == 0:
            return Fraction(0)
        q = power2(exponent(abs(v)) - self.digits_of(p))
        return to_integer(v / q, mode) * q

    def check_float(self, v, p):
        d = self.digits_of(p)
        if self.ieee:
            low, high = (-125, 128) if d == 24 else (-1021, 1024)
            least = power2(low - 1)
            if v != 0 and not least <= abs(v) <= power2(high) * (1 - power2(-d)):
                raise Bad
        elif v != 0:
            # a two's complement fraction and an exponent of 8 bits; FLOATUNDERFLOW must have a
            # negative counterpart
            if v > power2(127) * (1 - power2(-d)) or v < -power2(127):
                raise Bad
            if abs(v) < power2(-129) * (1 + power2(2 - d)):
                raise Bad if abs(v) < power2(-129) else Skip
        return v

    def float_bits(self, v, p):
        """The representation: (number of bits, bits)."""
        d = self.digits_of(p)
        if self.ieee:
            size, ebits = (32, 8) if d == 24 else (64, 11)
            if v == 0:
                return size, 0
            e = exponent(abs(v))
            m = int(abs(v) * power2(d - e)) - 2 ** (d - 1)
            return size, ((v < 0) << (size - 1)) | ((e + 2 ** (ebits - 1) - 2) << (d - 1)) | m
        size = 32 if d == 23 else 48
        if v == 0:
            return size, 0
        e = exponent(abs(v))
        if v < 0 and abs(v) == power2(e - 1):
            e -= 1              # -1.0 * 2**e is normalized, -0.5 is not
        m = int(v * power2(d - e)) & (2 ** (d + 1) - 1)
        high, low = m >> (d + 1 - 24), m & (2 ** (d + 1 - 24) - 1)
        return size, (((high << 8) | (e & 255)) << (size - 32)) | low

    def float_value(self, bits, p):
        """The value of a representation, the reverse of float_bits."""
        d = self.digits_of(p)
        if self.ieee:
            size, ebits = (32, 8) if d == 24 else (64, 11)
            if bits & (2 ** (size - 1) - 1) == 0:
                return Fraction(0)
            m = (bits & (2 ** (d - 1) - 1)) + 2 ** (d - 1)
            e = (bits >> (d - 1) & (2 ** ebits - 1)) - (2 ** (ebits - 1) - 2)
            return (-1 if bits >> (size - 1) else 1) * m * power2(e - d)
        size = 32 if d == 23 else 48
        high, low = bits >> (size - 32), bits & (2 ** (size - 32) - 1)
        return signed(high >> 8 << (size - 32) | low, d + 1) * power2(signed(high & 255, 8) - d)

    def fixed_fraction(self, s, f):
        return self.impl(s + f) - s

    def check_fixed(self, v, s, f):
        """The range of a fixed value (5.1.3)."""
        ff = self.fixed_fraction(s, f)
        if v < -power2(s) or v >= power2(s):
            raise Bad
        if v > power2(s) - power2(-ff):
            raise Skip          # between MAXFIXED and the next number that a longer format has
        return v


class Node:
    """A formula. level: 1 a sum or signed, 2 a term, 3 a factor, 4 a primary."""

    def __init__(self, text, type_, value, level=4, run=True, broken=None, leaf=None, quotient=None):
        self.text, self.type, self.value, self.level = text, type_, value, level
        self.run = run          # has only variables, so that nothing of it is known at compile time
        self.broken = broken    # the exception that using the value raises
        self.leaf = leaf        # for a named item: its attribute
        self.quotient = quotient    # the truncated value of fixed / integer

    def use(self):
        if self.broken:
            raise self.broken
        return self.value


def type_text(t, mode=""):
    letter = t[0] + ("," + mode if mode else "")
    return letter + " " + ",".join(str(n) for n in t[1:])


def signed(bits, size):
    return bits - (1 << size) if bits >> (size - 1) & 1 else bits


class Gen:
    def __init__(self, seed, profile):
        self.r = random.Random("%s %s" % (profile, seed))
        self.m = Machine(profile)
        self.decls = []
        self.body = []
        self.count = 0
        self.mode = "run"
        self.failed = None      # (formula, type) that violates a constraint

    def chance(self, p):
        return self.r.random() < p

    def name(self, letter):
        self.count += 1
        return "%s%d" % (letter * 2, self.count)

    # ------------------------------------------------------------ literals and named items

    def real_literal(self, v, digits):
        """A literal near a value, with this many digits: (text, exact value)."""
        with localcontext() as c:
            c.prec = digits
            d = Decimal(v.numerator) / Decimal(v.denominator)
        text = "{:.{}e}".format(abs(d), digits - 1) if d else "0.0"
        mantissa, _, e = text.partition("e")
        e = int(e or 0)
        plain = mantissa.replace(".", "")
        if "." not in mantissa:
            mantissa += "."
        kept = plain[:self.m.digits] + "0" * max(0, len(plain) - self.m.digits)
        value = Fraction(int(kept)) * Fraction(10) ** (e - len(plain) + 1)
        if 0 <= e < len(plain) and self.chance(0.5):
            text = plain[:e + 1] + "." + plain[e + 1:]
        elif e or self.chance(0.2):
            text = mantissa + "E" + self.r.choice(["", "+"] if e >= 0 else [""]) + str(e)
        else:
            text = mantissa
        return ("-" if d < 0 else "") + text, (-value if d < 0 else value)

    def literal_value(self, v, t, mode):
        """A real literal brought to a type (8.3.1)."""
        mode = mode.strip()
        if t[0] == "F":
            return self.m.check_float(self.m.round_float(v, t[1], mode or FLOAT_LITERAL), t[1])
        ff = self.m.fixed_fraction(t[1], t[2])
        if abs(v) > power2(t[1]) - power2(-t[2]):
            raise Skip          # beyond MAXFIXED(SS,FF), which 8.3.1 forbids
        return self.m.check_fixed(to_integer(v * power2(ff), mode) * power2(-ff), t[1], t[2])

    def digits(self):
        return self.r.choice([1, 2, 3, 5, 8, 12, 15, 17, 17, 18, 21])

    def random_value(self, t):
        """(text of a formula for the start value, value)."""
        r = self.r
        k = t[0]
        if k in "SU":
            hi = 2 ** t[1] - 1
            lo = -hi - 1 if k == "S" else 0
            v = r.choice([r.randint(lo, hi), r.randint(lo, hi), r.randint(max(lo, -20), min(hi, 20)),
                          r.randint(max(lo, -20), min(hi, 20)), hi, lo, lo + 1, hi // 2, 1, 0])
            if v == -(2 ** self.m.maxint):
                return "(-%d) - 1" % (-v - 1), v
            return str(v), v
        if k == "B":
            return self.bit_literal(t[1])
        if k == "C":
            s = "".join(r.choice("ABab 09*+Zz") for _ in range(t[1]))
            return "'%s'" % s, s
        mode = r.choice(["", "", "R", "T", "Z"])
        if k == "F":
            v = Fraction(r.uniform(-1, 1)) * power2(r.choice([0, 1, 4, 10, -3, -20, 40, r.randint(-60, 60)]))
            if self.chance(0.05):
                v *= power2(r.choice([-1, 1]) * (r.randint(60, 900) if t[1] > 24 and self.m.ieee else r.randint(20, 60)))
            if self.chance(0.3):
                v = Fraction(r.choice([1, 2, 3, 10, -1, -7, 100, 0]))
        else:
            v = Fraction(r.uniform(-1, 1)) * power2(t[1] - r.choice([0, 0, 1, 3]))
            if self.chance(0.1):
                v = Fraction(0)
            elif self.chance(0.1) and -10 <= t[1] <= 60:
                # the least value, whose negation the type does not hold
                text, exact = self.real_literal(-power2(t[1]), 21)
                return text, self.literal_value(exact, t, mode), mode
        text, exact = self.real_literal(v, self.digits())
        return text, self.literal_value(exact, t, mode), mode

    def bit_literal(self, size):
        r = self.r
        bead = r.choice([b for b in (1, 2, 3, 4, 5) if size % b == 0])
        beads = [r.choice([0, 2 ** bead - 1, r.randrange(2 ** bead), r.randrange(2 ** bead)]) for _ in range(size // bead)]
        v = 0
        for b in beads:
            v = v << bead | b
        return "%dB'%s'" % (bead, "".join("0123456789ABCDEFGHIJKLMNOPQRSTUV"[b] for b in beads)), v

    def item(self, t):
        """A variable, or a named constant."""
        for _ in range(50):
            try:
                got = self.random_value(t)
                break
            except (Bad, Skip):
                pass
        else:
            raise Skip
        text, value = got[:2]
        mode = got[2] if len(got) > 2 else ""
        run = self.mode == "run" or self.mode == "mixed" and self.chance(0.6)
        n = self.name("V" if run else "K")
        if run:
            self.decls.append("ITEM %s %s;" % (n, type_text(t, mode)))
            self.body.append("%s = %s;" % (n, text))
        else:
            self.decls.append("CONSTANT ITEM %s %s = %s;" % (n, type_text(t, mode), text))
        return Node(n, t, value, 4, run, None, mode or " ")

    # ------------------------------------------------------------ building formulas

    def paren(self, n, least):
        if n.level < least or self.chance(0.1):
            return "(%s)" % n.text
        return n.text

    def finish(self, text, t, compute, level, *parts, **more):
        """The node of an operator; a violated constraint is kept until the value is used."""
        run = all(p.run for p in parts)
        for p in parts:
            p.use()
        try:
            value, broken = compute(), None
        except Bad:
            value, broken = None, Bad()
            if run:
                self.failed = (text, t)
        return Node(text, t, value, level, run, broken, **more)

    LEVELS = {"+": (1, 2, 1), "-": (1, 2, 1), "*": (2, 3, 2), "/": (2, 3, 2), "MOD": (2, 3, 2), "**": (3, 4, 3)}

    def join(self, a, op, b):
        left, right, level = self.LEVELS[op]
        return "%s %s %s" % (self.paren(a, left), op, self.paren(b, right)), level

    # ---------------- integers

    def int_type(self):
        r = self.r
        n = self.m.maxint
        return (r.choice("SSSU"), r.choice([1, 3, 7, 8, 15, 15, 16, n // 2, n // 2 + 1, n - 1, n, r.randint(1, n)]))

    def small(self, lo, hi):
        """An integer operand in a range, as an exponent or a count."""
        for _ in range(60):
            if self.chance(0.4) and lo >= 0:
                v = self.r.randint(lo, hi)
                return Node(str(v), ("S", self.m.impl(v.bit_length())), v, 4, False)
            keep = len(self.decls), len(self.body)
            v = self.r.randint(lo, hi)
            run = self.mode == "run" or self.mode == "mixed" and self.chance(0.6)
            n = self.name("V" if run else "K")
            t = ("S", max(1, v.bit_length()))
            self.decls.append("ITEM %s %s;" % (n, type_text(t)) if run
                              else "CONSTANT ITEM %s %s = %d;" % (n, type_text(t), v))
            if run:
                self.body.append("%s = %d;" % (n, v))
            del keep
            return Node(n, t, v, 4, run)

    def int_result(self, *sizes):
        return ("S", self.m.impl(max(sizes)))

    def check_int(self, v, t):
        lo = -(2 ** t[1]) if t[0] == "S" else 0
        if not lo <= v < 2 ** t[1]:
            raise Bad
        return v

    def integer(self, depth):
        r = self.r
        if depth <= 0 or self.chance(0.12):
            if self.chance(0.2) and self.mode != "run":
                v = r.choice([r.randint(0, 20), r.getrandbits(r.randint(1, self.m.maxint))])
                return Node(str(v), ("S", self.m.impl(max(1, v.bit_length()))), v, 4, False)
            return self.item(self.int_type())
        op = r.choice(["+", "-", "*", "/", "/", "MOD", "MOD", "**", "neg", "abs", "sgn", "conv", "conv", "conv", "bits", "floor"])
        if op in ("+", "-", "*", "/", "MOD", "**"):
            a = self.integer(depth - 1)
            b = self.small(-3, 12) if op == "**" else self.integer(depth - 1)
            text, level = self.join(a, op, b)
            t = self.int_result(a.type[1], b.type[1])
            x, y = a.use(), b.use()

            def compute():
                if op == "+":
                    v = x + y
                elif op == "-":
                    v = x - y
                elif op == "*":
                    v = x * y
                elif op == "**":
                    if y < 0:
                        if x == 0:
                            raise Bad
                        v = to_integer(Fraction(1, x ** -y), "Z")
                    else:
                        v = x ** y
                else:
                    if y == 0:
                        raise Bad
                    v = abs(x) // abs(y) * (1 if (x < 0) == (y < 0) else -1)
                    if op == "MOD":
                        v = x - v * y
                return self.check_int(v, t)
            return self.finish(text, t, compute, level, a, b)
        if op == "neg":
            a = self.integer(depth - 1)
            t = self.int_result(a.type[1])
            return self.finish("-" + self.paren(a, 2), t, lambda: self.check_int(-a.value, t), 1, a)
        if op == "abs":
            a = self.integer(depth - 1)
            t = self.int_result(a.type[1])
            return self.finish("ABS(%s)" % a.text, t, lambda: self.check_int(abs(a.value), t), 4, a)
        if op == "sgn":
            a = self.numeric(depth - 1)
            return self.finish("SGN(%s)" % a.text, ("S", 1), lambda: (a.value > 0) - (a.value < 0), 4, a)
        if op == "floor":
            if self.mode == "const":
                raise Skip      # not among the functions that 5.0 calls known at compile time
            a = self.floating(depth - 1)
            t = ("S", self.m.maxint)
            name = r.choice(["FLOOR", "CEILING"])
            return self.finish("%s(%s)" % (name, a.text), t, lambda: self.check_int(
                floor(a.value) if name == "FLOOR" else -floor(-a.value), t), 4, a)
        t = self.int_type()
        mode = r.choice(["", "", "R", "T", "Z"])
        head = "(* %s *)" % type_text(t, mode)
        if op == "bits":
            a = self.bits(depth - 1)
            size = t[1] + (t[0] == "S")
            if a.type[1] > size:
                raise Skip
            return self.finish("%s(%s)" % (head, a.text), t, lambda: signed(a.value, size) if t[0] == "S" else a.value,
                               4, a)
        a = self.numeric(depth - 1)
        return self.finish("%s(%s)" % (head, a.text), t, lambda: self.check_int(to_integer(a.value, mode), t), 4, a)

    def numeric(self, depth):
        return self.r.choice([self.integer, self.floating, self.fixed])(depth)

    # ---------------- floating values

    def precision(self):
        a, b = self.m.floats
        return self.r.choice([a, a, b, b, b, a + 1, a - 1, self.r.randint(1, b)])

    def with_literal(self, a):
        """A literal as the second operand: it takes the type and the attribute of a named item."""
        size = abs(a.value) if a.value else Fraction(1)
        v = Fraction(self.r.uniform(0.01, 1.9)) * size
        text, exact = self.real_literal(v, self.digits())
        try:
            return Node(text, a.type, self.literal_value(exact, a.type, a.leaf), 4, a.run, None, a.leaf)
        except Bad:
            raise Skip

    def floating(self, depth):
        r = self.r
        if depth <= 0 or self.chance(0.12):
            return self.item(("F", self.precision()))
        op = r.choice(["+", "-", "*", "/", "+", "-", "*", "/", "**", "neg", "abs", "conv", "conv", "bits"])
        if op in ("+", "-", "*", "/", "**"):
            a = self.floating(depth - 1)
            if op == "**":
                b = self.small(-6, 9)
                p = a.type[1]
            else:
                b = self.with_literal(a) if a.leaf and self.chance(0.3) else self.floating(depth - 1)
                if op in "+-" and self.chance(0.4) and a.leaf and not b.leaf:
                    a, b = b, a
                p = max(a.type[1], b.type[1])
            text, level = self.join(a, op, b)
            x, y = a.use(), b.use()

            def compute():
                if op == "+":
                    v = x + y
                elif op == "-":
                    v = x - y
                elif op == "*":
                    v = x * y
                elif y == 0 and op == "/" or op == "**" and x == 0 and y < 0:
                    raise Bad
                else:
                    v = x / y if op == "/" else x ** y
                return self.m.check_float(self.m.round_float(v, p, "N" if self.m.ieee else "T"), p)
            return self.finish(text, ("F", p), compute, level, a, b)
        if op == "neg":
            a = self.floating(depth - 1)
            return self.finish("-" + self.paren(a, 2), a.type, lambda: self.m.check_float(-a.value, a.type[1]), 1, a)
        if op == "abs":
            a = self.floating(depth - 1)
            return self.finish("ABS(%s)" % a.text, a.type, lambda: self.m.check_float(abs(a.value), a.type[1]), 4, a)
        p = self.precision()
        mode = r.choice(["", "", "R", "T", "Z"])
        head = "(* %s *)" % type_text(("F", p), mode)
        if op == "bits":
            self.float_as_bits()
            a = self.item(("F", p))
            size = self.m.float_bits(a.value, p)[0]
            return self.finish("%s((* B %d *)(%s))" % (head, size, a.text), ("F", p), lambda: a.value, 4, a)
        if self.chance(0.15) and self.mode != "run":
            text, v = self.real_literal(Fraction(r.uniform(-9, 9)), self.digits())
            return Node("%s(%s)" % (head, text), ("F", p), self.literal_value(v, ("F", p), mode), 4, False)
        a = self.numeric(depth - 1)
        return self.finish("%s(%s)" % (head, a.text), ("F", p),
                           lambda: self.m.check_float(self.m.round_float(a.value, p, mode), p), 4, a)

    # ---------------- fixed values

    def fixed_type(self, scale=None):
        r = self.r
        n = self.m.maxint
        s = scale if scale is not None else r.choice([r.randint(0, 12), r.randint(0, 12), r.randint(-12, n)])
        total = r.choice([r.randint(1, n), r.randint(1, n // 2), n, n // 2])
        return ("A", s, total - s)

    def fixed(self, depth, scale=None):
        r = self.r
        if depth <= 0 or self.chance(0.12):
            return self.item(self.fixed_type(scale))
        op = r.choice(["+", "-", "+", "-", "*", "*", "times", "over", "over", "neg", "abs", "conv", "conv", "conv", "bits"])
        if scale is not None and op in ("*", "times", "over"):
            op = "conv"
        if op in ("+", "-"):
            a = self.fixed(depth - 1, scale)
            if a.leaf and self.chance(0.3):
                b = self.with_literal(a)
            else:
                b = self.fixed(depth - 1, a.type[1])
            s, f = a.type[1], max(a.type[2], b.type[2])
            text, level = self.join(a, op, b)
            return self.finish(text, ("A", s, f), lambda: self.m.check_fixed(
                a.value + b.value if op == "+" else a.value - b.value, s, f), level, a, b)
        if op == "*":
            a, b = self.fixed(depth - 1), self.fixed(depth - 1)
            text, level = self.join(a, "*", b)
            t = ("A", a.type[1] + b.type[1], a.type[2] + b.type[2])
            v = a.use() * b.use()
            broken = None
            if not 0 < t[1] + t[2] <= self.m.maxint or abs(t[1]) > 127:
                broken = Skip()
            else:
                try:
                    self.m.check_fixed(v, t[1], t[2])
                except (Bad, Skip) as e:
                    broken = e
            return Node(text, t, v, level, a.run and b.run, broken)
        if op in ("times", "over"):
            a, b = self.fixed(depth - 1), self.integer(depth - 1) if self.chance(0.3) else self.small(-9, 9)
            t = a.type
            x, y = a.use(), b.use()
            if op == "times":
                text, level = self.join(a, "*", b) if self.chance(0.6) else self.join(b, "*", a)
                broken = None
                try:
                    self.m.check_fixed(x * y, t[1], t[2])
                except (Bad, Skip) as e:
                    broken = e
                return Node(text, t, x * y, level, a.run and b.run, broken)
            text, level = self.join(a, "/", b)
            ff = self.m.fixed_fraction(t[1], t[2])

            def compute():
                if y == 0:
                    raise Bad
                return self.m.check_fixed(to_integer(x / y * power2(ff), "Z") * power2(-ff), t[1], t[2])
            n = self.finish(text, t, compute, level, a, b)
            if y:
                n.quotient = x / y
            return n
        if op == "neg":
            a = self.fixed(depth - 1, scale)
            return self.finish("-" + self.paren(a, 2), a.type,
                               lambda: self.m.check_fixed(-a.value, a.type[1], a.type[2]), 1, a)
        if op == "abs":
            a = self.fixed(depth - 1, scale)
            return self.finish("ABS(%s)" % a.text, a.type,
                               lambda: self.m.check_fixed(abs(a.value), a.type[1], a.type[2]), 4, a)
        t = self.fixed_type(scale)
        mode = r.choice(["", "", "R", "T", "Z"])
        head = "(* %s *)" % type_text(t, mode)
        ff = self.m.fixed_fraction(t[1], t[2])

        def converted(v):
            v = to_integer(v * power2(ff), mode) * power2(-ff)
            if not -power2(t[1]) <= v <= power2(t[1]) - power2(-t[2]):
                raise Bad       # not in the value set of the type (2.1.1.3), so illegal (7.0)
            return v
        if op == "bits":
            a = self.bits(depth - 1, t[1] + t[2] + 1)
            return self.finish("%s(%s)" % (head, a.text), t,
                               lambda: signed(a.value, a.type[1]) * power2(-t[2]), 4, a)
        if self.chance(0.35):
            # a quotient by a fixed value is exact, and must stand in a conversion
            a = self.integer(depth - 1) if self.chance(0.4) else self.fixed(depth - 1)
            b = self.with_literal(a) if a.leaf and a.type[0] == "A" and self.chance(0.2) else self.fixed(depth - 1)

            def compute():
                if b.value == 0:
                    raise Bad
                return converted(Fraction(a.value) / b.value)
            return self.finish("%s(%s)" % (head, self.join(a, "/", b)[0]), t, compute, 4, a, b)
        a = self.numeric(depth - 1)
        if a.type[0] == "A" and a.value is not None:
            # the operand is evaluated exactly, and its own range does not matter
            if a.quotient is not None and a.quotient != a.value:
                raise Skip      # an open question: truncated by 5.1.3 (division), exact by its last paragraph
            a = Node(a.text, a.type, a.value, a.level, a.run)
        return self.finish("%s(%s)" % (head, a.text), t, lambda: converted(a.value), 4, a)

    # ---------------- bits

    def float_as_bits(self):
        """The bytecode compiler does not translate these conversions, and neither implementation
        knows them at compile time; so they are rare."""
        if self.mode == "const" or not self.chance(0.1):
            raise Skip

    def bits(self, depth, size=None):
        r = self.r
        if depth <= 0 or self.chance(0.12):
            n = size or r.choice([1, 1, 2, 7, 8, 9, 16, 31, 32, 33, 63, 64, r.randint(1, 64)])
            if self.mode != "run" and self.chance(0.3):
                text, v = self.bit_literal(n)
                return Node(text, ("B", n), v, 4, False)
            return self.item(("B", n))
        op = r.choice(["logic", "logic", "logic", "not", "shift", "shift", "bit", "bit", "conv", "of", "of", "rel", "rel"])
        if size is not None and op in ("logic", "rel", "of"):
            op = "conv"
        if op == "logic":
            name = r.choice(["AND", "OR", "XOR", "EQV"])
            parts = [self.bits(depth - 1) for _ in range(r.choice([2, 2, 3]))]
            n = max(p.type[1] for p in parts)

            def compute():
                v = parts[0].value
                for i, p in enumerate(parts[1:]):
                    if name == "EQV":
                        # step by step: the size is that of the operands so far
                        k = max(q.type[1] for q in parts[:i + 2])
                        v = ~(v ^ p.value) & (2 ** k - 1)
                    else:
                        v = {"AND": v & p.value, "OR": v | p.value, "XOR": v ^ p.value}[name]
                return v
            if name == "EQV" and len({p.type[1] for p in parts}) > 1 and len(parts) > 2:
                raise Skip      # the padding of the shorter operands of a chain is not determined
            return self.finish((" %s " % name).join(self.paren(p, 4) for p in parts), ("B", n), compute, 1, *parts)
        if op == "not":
            a = self.bits(depth - 1, size)
            return self.finish("NOT " + self.paren(a, 4), a.type, lambda: ~a.value & (2 ** a.type[1] - 1), 1, a)
        if op == "shift":
            a = self.bits(depth - 1, size)
            n = a.type[1]
            k = self.small(0, n + 2)
            name = r.choice(["SHIFTL", "SHIFTR"])
            return self.finish("%s(%s, %s)" % (name, a.text, k.text), a.type, lambda: (
                a.value << k.value & (2 ** n - 1) if name == "SHIFTL" else a.value >> k.value), 4, a, k)
        if op == "bit":
            a = self.bits(depth - 1, size)
            n = a.type[1]
            first = self.small(0, n - 1)
            count = self.small(0 if self.chance(0.05) else 1, n - first.value + (1 if self.chance(0.05) else 0))

            def compute():
                if count.value <= 0 or first.value + count.value > n:
                    raise Bad
                return a.value >> (n - first.value - count.value) & (2 ** count.value - 1)
            return self.finish("BIT(%s, %s, %s)" % (a.text, first.text, count.text), a.type, compute, 4, a, first, count)
        if op == "rel":
            return self.relation(depth - 1)
        n = size or r.randint(1, 64)
        if op == "conv":
            a = self.bits(depth - 1)
            return self.finish("(* B %d *)(%s)" % (n, a.text), ("B", n), lambda: a.value & (2 ** n - 1), 4, a)
        a = self.r.choice([self.integer, self.floating, self.chars])(depth - 1)

        if a.type[0] == "F":
            self.float_as_bits()

        def bits_of():
            k = a.type[0]
            if k == "F":
                v = self.m.float_bits(a.value, a.type[1])[1]
            elif k == "C":
                v = int.from_bytes(a.value.encode("ascii"), "big")
            else:
                v = a.value & (2 ** (a.type[1] + (k == "S")) - 1)
            return v & (2 ** n - 1)
        return self.finish("(* B %d *)(%s)" % (n, a.text), ("B", n), bits_of, 4, a)

    def relation(self, depth):
        r = self.r
        op = r.choice(["=", "<>", "<", ">", "<=", ">="])
        kind = r.choice("IIFFAABC")
        make = {"I": self.integer, "F": self.floating, "A": self.fixed, "B": self.bits, "C": self.chars}[kind]
        a = make(depth)
        if kind in "FA" and a.leaf and self.chance(0.5):
            b = self.with_literal(a)
        elif kind == "A":
            b = self.fixed(depth, a.type[1] if self.chance(0.5) else None)
            if max(a.type[1], b.type[1]) + max(a.type[2], b.type[2]) > self.m.maxint:
                raise Skip
        else:
            b = make(depth)
        x, y = a.use(), b.use()
        level = 1
        if kind == "B":
            op = r.choice(["=", "<>"])
            level = 4           # the operands are primaries
        if kind == "C":
            n = max(len(x), len(y))
            x, y = x.ljust(n), y.ljust(n)
        v = {"=": x == y, "<>": x != y, "<": x < y, ">": x > y, "<=": x <= y, ">=": x >= y}[op]
        return Node("%s %s %s" % (self.paren(a, level), op, self.paren(b, level)), ("B", 1), int(v), 1, a.run and b.run)

    # ---------------- characters

    def chars(self, depth):
        r = self.r
        if depth <= 0 or self.chance(0.3):
            return self.item(("C", r.randint(1, 8)))
        a = self.chars(depth - 1)
        if self.chance(0.4):
            n = r.randint(1, 8)
            return self.finish("(* C %d *)(%s)" % (n, a.text), ("C", n), lambda: a.value[:n].ljust(n), 4, a)
        n = a.type[1]
        first = self.small(0, n - 1)
        count = self.small(1, n - first.value)
        return self.finish("BYTE(%s, %s, %s)" % (a.text, first.text, count.text), a.type,
                           lambda: a.value[first.value:first.value + count.value].ljust(n), 4, a, first, count)

    # ------------------------------------------------------------ mathematical functions

    def function(self):
        """A function of the C or Java library: its result may differ in the last places."""
        r = self.r
        name = r.choice(["SQRT", "SIN", "COS", "TAN", "ARCSIN", "ARCCOS", "ARCTAN", "EXP", "LN", "LOG10", "ARCTAN2", "**"])
        p = self.precision()
        for _ in range(200):
            keep = len(self.decls), len(self.body)
            a = self.item(("F", p))
            b = self.item(("F", p)) if name in ("ARCTAN2", "**") else None
            x, y = a.value, b.value if b else None
            if (name in ("SQRT", "LN", "LOG10", "**") and x <= 0 or name in ("ARCSIN", "ARCCOS") and abs(x) > 1
                    or name in ("SIN", "COS", "TAN") and abs(x) > 1000 or name == "EXP" and abs(x) > 60 or x == 0
                    or name == "**" and abs(y) > 20 or name == "ARCTAN2" and y == 0 or not power2(-50) < abs(x) < power2(50)):
                del self.decls[keep[0]:], self.body[keep[1]:]
                continue
            v = math_value(name, x, y)
            limit = power2(100)
            if not 1 / limit < abs(v) < limit:
                raise Skip
            text = "%s ** %s" % (a.text, b.text) if name == "**" else \
                "%s(%s)" % (name, a.text + (", " + b.text if b else ""))
            return Node(text, ("F", p), v, 1)
        raise Skip

    # ------------------------------------------------------------ cases

    def show_bits(self, text, bead):
        return "PUTB(SYSOUT, %s, %d, 0); ENDREC(SYSOUT);" % (text, bead)

    def show_float(self, n):
        name = self.name("W")
        self.decls.append("ITEM %s %s;" % (name, type_text(n.type)))
        self.body += ["%s = %s;" % (name, n.text), self.show_bits("(* B 64 *)(REP(%s))" % name, 4)]

    def beads(self, v, bead):
        s = ""
        while True:
            s = "0123456789ABCDEFGHIJKLMNOPQRSTUV"[v & (2 ** bead - 1)] + s
            v >>= bead
            if not v:
                return s

    def show(self, n):
        """Appends the statements that print a value; returns the expected line."""
        r = self.r
        t, k = n.type, n.type[0]
        if self.mode == "const" and not n.run and k in "SUFABC":
            name = self.name("R")
            mode = r.choice(["", "R", "Z"]) if k in "FA" else ""
            self.decls.append("CONSTANT ITEM %s %s = %s;" % (name, type_text(t, mode), n.text))
            v = n.value
            if k == "A":
                ff = self.m.fixed_fraction(t[1], t[2])
                v = self.m.check_fixed(to_integer(v * power2(ff), mode) * power2(-ff), t[1], t[2])
            n = Node(name, t, v, 4, False)
        if k in "SU":
            if t[1] < self.m.word and self.chance(0.25):
                return self.stored(n)
            self.body.append("PUTI(SYSOUT, %s, 0); ENDREC(SYSOUT);" % n.text)
            return str(n.value)
        if k == "F":
            how = r.choice("bbbfe")
            if how == "b":
                self.show_float(n)
                return self.beads(self.m.float_bits(n.value, t[1])[1], 4)
            digits = r.randint(0, 30)
            if how == "f" and abs(n.value) < 10 ** 40:
                self.body.append("PUTF(SYSOUT, %s, 0, %d); ENDREC(SYSOUT);" % (n.text, digits))
                i = to_integer(abs(n.value) * 10 ** digits, "R")
                s = str(i).rjust(digits + 1, "0")
                s = s[:-digits] + "." + s[-digits:] if digits else s
                return ("-" if n.value < 0 and i else "") + s
            self.body.append("PUTE(SYSOUT, %s, 0, %d); ENDREC(SYSOUT);" % (n.text, digits))
            return scientific(n.value, digits)
        if k == "A":
            return self.stored(n)
        if k == "C":
            self.body.append("PUTA(SYSOUT, %s, %d); PUTA(SYSOUT, '!', 1); ENDREC(SYSOUT);" % (n.text, t[1]))
            return n.value + "!"
        bead = r.randint(1, 5)
        self.body.append(self.show_bits("(%s)" % n.text, bead))
        return self.beads(n.value, bead)

    def stored(self, n):
        """Assigns a value to an item, or to an item in a specified table, and prints its bits."""
        r = self.r
        t = n.type
        mode = r.choice(["", "R", "T", "Z"]) if t[0] == "A" else ""
        size = t[1] + 1 if t[0] == "S" else t[1] if t[0] == "U" else t[1] + t[2] + 1
        packed = size <= self.m.word and self.chance(0.6)
        name = self.name("W")
        if packed:
            bit = r.randint(0, self.m.word - size)
            self.decls.append("TABLE T%s (0:1) W 2; BEGIN ITEM %s %s POS(%d, %d); END"
                              % (name, name, type_text(t, mode), bit, r.randint(0, 1)))
            name += "(%d)" % r.randint(0, 1)
        else:
            self.decls.append("ITEM %s %s;" % (name, type_text(t, mode)))
        self.body.append("%s = %s;" % (name, n.text))
        if t[0] == "A":
            ff = t[2] if packed else self.m.fixed_fraction(t[1], t[2])
            v = to_integer(n.value * power2(ff), mode)
            if v >= 2 ** (t[1] + ff):
                raise Bad       # rounded beyond the range of the item (docs/interpretations.md)
            size = t[1] + ff + 1
        else:
            v = n.value
            if not packed:
                size = self.m.impl(t[1]) + 1
        self.body.append(self.show_bits("(* B 64 *)(REP(%s))" % name, 4))
        return self.beads(v & (2 ** size - 1), 4)

    def case(self):
        """One case: the expected line, or None if the program must stop."""
        r = self.r
        self.mode = r.choice(["run", "run", "run", "mixed", "const"])
        self.failed = None
        if self.chance(0.08):
            self.mode = "run"
            n = self.function()
            self.show_float(n)
            return ("near", n.value, n.type[1])
        make = r.choice([self.integer, self.integer, self.floating, self.floating, self.fixed, self.fixed,
                         self.fixed, self.bits, self.bits, self.chars])
        n = make(r.choice([1, 1, 2, 2, 3]))
        n.use()
        return self.show(n)

    def program(self):
        """(text, expected lines, whether the program must stop after them)."""
        lines, stops = [], False
        wanted = self.r.randint(8, 14)
        last_fails = self.chance(0.4)
        tries = 0
        while len(lines) < wanted or last_fails:
            tries += 1
            keep = len(self.decls), len(self.body)
            try:
                line = self.case()
                if len(lines) < wanted:
                    lines.append(line)
                    continue
            except Skip:
                pass
            except Bad:
                if len(lines) >= wanted and self.failed:
                    text, t = self.failed
                    name = self.name("W")
                    self.decls.append("ITEM %s %s;" % (name, type_text(t)))
                    self.body.append("%s = %s;" % (name, text))
                    stops = True
                    break
            except OverflowError:
                pass
            del self.decls[keep[0]:], self.body[keep[1]:]
            if tries > 3000:
                break
        text = ["START !COMPOOL ('J73IO');", "PROGRAM EXACT;", "BEGIN"]
        text += ["  " + x for x in self.decls + self.body]
        if stops:
            text.append("  PUTA(SYSOUT, 'not stopped', 0); ENDREC(SYSOUT);")
        return "\n".join(text + ["END", "TERM"]) + "\n", lines, stops


def scientific(v, digits):
    if v == 0:
        return "0" + ("." + "0" * digits if digits else "") + "E+00"
    a, e = abs(v), 0
    while a >= Fraction(10) ** (e + 1):
        e += 1
    while a < Fraction(10) ** e:
        e -= 1
    i = to_integer(a * Fraction(10) ** (digits - e), "R")
    if i >= 10 ** (digits + 1):
        e += 1
        i = to_integer(a * Fraction(10) ** (digits - e), "R")
    s = str(i)
    return "%s%s%sE%s%02d" % ("-" if v < 0 else "", s[0], "." + s[1:] if digits else "", "-" if e < 0 else "+", abs(e))


# ---------------------------------------------------------------- mathematical functions, 60 digits

def arctan(x):
    """For a Decimal, by halving the angle until the series converges quickly."""
    n = 0
    while abs(x) > Decimal("0.05"):
        x = x / (1 + (1 + x * x).sqrt())
        n += 1
    total, term, k = Decimal(0), x, 1
    while abs(term) > Decimal(10) ** -75 * abs(x) if x else False:
        total += term / k
        term = -term * x * x
        k += 2
    return total * 2 ** n


def sine_cosine(x):
    pi = 4 * arctan(Decimal(1))
    x = x - 2 * pi * (x / (2 * pi)).to_integral_value()
    results = []
    for term, k in ((x, 1), (Decimal(1), 0)):
        total = Decimal(0)
        while abs(term) > Decimal(10) ** -75:
            total += term
            term = -term * x * x / ((k + 1) * (k + 2))
            k += 2
        results.append(total)
    return results


def math_value(name, x, y):
    with localcontext() as c:
        c.prec = 90
        a = Decimal(x.numerator) / Decimal(x.denominator)
        b = Decimal(y.numerator) / Decimal(y.denominator) if y is not None else None
        half_pi = 2 * arctan(Decimal(1))
        if name == "SQRT":
            v = a.sqrt()
        elif name == "EXP":
            v = a.exp()
        elif name == "LN":
            v = a.ln()
        elif name == "LOG10":
            v = a.log10()
        elif name == "**":
            v = (b * a.ln()).exp()
        elif name == "ARCTAN":
            v = arctan(a)
        elif name == "ARCTAN2":
            v = arctan(a / b)
            if b < 0:
                v += 2 * half_pi if a > 0 else -2 * half_pi
        elif name in ("ARCSIN", "ARCCOS"):
            v = arctan(a / (1 - a * a).sqrt()) if abs(a) != 1 else half_pi * a
            if name == "ARCCOS":
                v = half_pi - v
        else:
            s, k = sine_cosine(a)
            v = {"SIN": s, "COS": k, "TAN": s / k}[name]
        return Fraction(v)


def generate(seed, profile="j73-64"):
    return Gen(seed, profile).program()


if __name__ == "__main__":
    import sys
    program = generate(*sys.argv[1:])
    sys.stdout.write(program[0])
    print(program[1:])
