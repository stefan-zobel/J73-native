package devices;

import org.j73.bus.BusDevice;
import org.j73.bus.BusException;
import org.j73.bus.Window;

/**
 * The devices of tests/devices/test_devices.c for J73-jvm, which gives the expected output of the
 * test programs.
 */
public final class TestDevices {

    private TestDevices() {}

    /** SENSOR, as in test_devices.c. */
    public static final class Sensor implements BusDevice {

        @Override
        public String name() {
            return "SENSOR";
        }

        @Override
        public Connection open(String options, Window window) throws BusException {
            if (window.words() < 4) {
                throw new BusException(BusException.Kind.WINDOW, "SENSOR needs 4 words");
            }
            window.set(0, -3);
            window.set(1, 384);
            window.set(2, 0xA5C3);
            return new Connection() {
                @Override
                public boolean frame() {
                    window.set(0, 2 * window.getSigned(3));
                    return true;
                }

                @Override
                public void close() {
                    System.err.print("SENSOR closed\n");
                    System.err.flush();
                }
            };
        }
    }

    /** BROKEN, as in test_devices.c. */
    public static final class Broken implements BusDevice {

        @Override
        public String name() {
            return "BROKEN";
        }

        @Override
        public Connection open(String options, Window window) {
            if (options.equals("OPEN")) {
                throw new IllegalStateException("no hardware");
            }
            boolean outside = options.equals("OUTSIDE");
            boolean close = options.equals("CLOSE");
            return new Connection() {
                @Override
                public boolean frame() {
                    if (outside) {
                        window.set(window.words(), 0);
                    }
                    throw new IllegalStateException("sensor lost");
                }

                @Override
                public void close() {
                    if (close) {
                        throw new IllegalStateException("stuck");
                    }
                }
            };
        }
    }

    /** PLANT, as in test_devices.c. */
    public static final class Plant implements BusDevice {

        @Override
        public String name() {
            return "PLANT";
        }

        @Override
        public Connection open(String options, Window window) throws BusException {
            if (!options.isEmpty()) {
                throw new BusException(BusException.Kind.OPTION, "PLANT takes no options");
            }
            if (window.words() < 2) {
                throw new BusException(BusException.Kind.WINDOW, "PLANT needs 2 words");
            }
            double[] level = {0.0};
            int[] frames = {0};
            return () -> {
                double valve = window.getSigned(0) / 32768.0;
                double next = level[0] + 0.02 * (2.0 * valve - 0.5 * Math.sqrt(level[0]));
                level[0] = next > 0.0 ? next : 0.0;
                window.set(1, (long) Math.floor(level[0] * 256 + 0.5));
                frames[0]++;
                return frames[0] < 40;
            };
        }
    }
}
