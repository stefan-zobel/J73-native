import java.math.BigDecimal;
import java.math.BigInteger;
import java.math.MathContext;
import java.math.RoundingMode;
import java.util.Random;

/**
 * Writes the expectations of the unit test of the big numbers: operations on random numbers, with
 * the results of java.math. Run with: java tools/BignumCases.java > tests/unit/data/bignum.txt
 */
public class BignumCases {
    static final Random R = new Random(73);
    static final RoundingMode[] MODES = {RoundingMode.FLOOR, RoundingMode.DOWN, RoundingMode.HALF_UP,
            RoundingMode.HALF_EVEN};

    static BigInteger integer() {
        int bits = switch (R.nextInt(6)) {
            case 0 -> R.nextInt(8);
            case 1 -> 31 + R.nextInt(3);
            case 2 -> 63 + R.nextInt(3);
            case 3 -> R.nextInt(70);
            default -> R.nextInt(400);
        };
        BigInteger v = new BigInteger(bits, R);
        if (R.nextInt(8) == 0 && bits > 0) {
            v = BigInteger.ONE.shiftLeft(bits).subtract(BigInteger.valueOf(R.nextInt(2)));
        }
        return R.nextBoolean() ? v.negate() : v;
    }

    static BigDecimal decimal() {
        BigDecimal d = new BigDecimal(integer(), R.nextInt(60) - 20);
        return R.nextInt(5) == 0 ? d.stripTrailingZeros() : d;
    }

    static String dec(BigDecimal d) {
        return d.unscaledValue() + " " + d.scale();
    }

    static void line(Object... parts) {
        StringBuilder sb = new StringBuilder();
        for (Object p : parts) {
            if (sb.length() > 0) {
                sb.append('\t');
            }
            sb.append(p);
        }
        System.out.print(sb.append('\n'));
    }

    public static void main(String[] args) {
        for (int i = 0; i < 400; i++) {
            BigInteger a = integer();
            BigInteger b = integer();
            int n = R.nextInt(200);
            line("add", a, b, a.add(b));
            line("sub", a, b, a.subtract(b));
            line("mul", a, b, a.multiply(b));
            if (b.signum() != 0) {
                line("div", a, b, a.divide(b));
                line("rem", a, b, a.remainder(b));
                line("mod", a, b.abs(), a.mod(b.abs()));
            }
            line("shl", a, n, a.shiftLeft(n));
            line("shr", a, n, a.shiftRight(n));
            line("and", a, b, a.and(b));
            line("or", a, b, a.or(b));
            line("xor", a, b, a.xor(b));
            line("not", a, a.not());
            line("bitlen", a, a.bitLength());
            line("testbit", a, n, a.testBit(n) ? 1 : 0);
            line("cmp", a, b, a.compareTo(b));
            line("pow", a, n % 12, a.pow(n % 12));
            line("long", a, a.longValue());
        }
        for (int i = 0; i < 400; i++) {
            BigDecimal x = decimal();
            BigDecimal y = decimal();
            RoundingMode mode = MODES[R.nextInt(MODES.length)];
            int digits = 1 + R.nextInt(60);
            int scale = R.nextInt(50) - 15;
            line("dadd", dec(x), dec(y), dec(x.add(y)));
            line("dsub", dec(x), dec(y), dec(x.subtract(y)));
            line("dmul", dec(x), dec(y), dec(x.multiply(y)));
            line("dcmp", dec(x), dec(y), x.compareTo(y));
            if (y.signum() != 0) {
                line("ddiv", dec(x), dec(y), digits, mode, dec(x.divide(y, new MathContext(digits, mode))));
            }
            line("dscale", dec(x), scale, mode, dec(x.setScale(scale, mode)));
            line("dstrip", dec(x), dec(x.stripTrailingZeros()));
            line("dplain", dec(x), x.toPlainString());
            line("dprec", dec(x), x.precision());
            line("dint", dec(x), x.toBigInteger());
            line("dround", dec(x), digits, mode, dec(x.round(new MathContext(digits, mode))));
            line("ddouble", dec(x), Long.toHexString(Double.doubleToRawLongBits(x.doubleValue())));
            double d = switch (R.nextInt(4)) {
                case 0 -> Double.longBitsToDouble(R.nextLong());
                case 1 -> R.nextGaussian() * 1e-310;
                case 2 -> R.nextInt(100000) / 64.0;
                default -> R.nextGaussian();
            };
            if (!Double.isNaN(d) && !Double.isInfinite(d)) {
                line("dfrom", Long.toHexString(Double.doubleToRawLongBits(d)), dec(new BigDecimal(d)));
                line("ddouble", dec(new BigDecimal(d)), Long.toHexString(Double.doubleToRawLongBits(d)));
            }
        }
        line("dparse", "1.50E3", dec(new BigDecimal("1.50E3")));
        line("dparse", ".5", dec(new BigDecimal(".5")));
        line("dparse", "12.E-2", dec(new BigDecimal("12.E-2")));
        line("dparse", "007", dec(new BigDecimal("007")));
    }
}
