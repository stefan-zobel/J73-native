import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.List;
import org.j73.engine.InterpEngine;
import org.j73.jvm.JvmEngine;
import org.j73.spi.Diagnostic;
import org.j73.spi.Profile;
import org.j73.spi.RunResult;
import org.j73.spi.SourceSet;
import org.j73.testing.TestData;

/**
 * Runs programs with both engines of J73-jvm; used by tools/exact.py. For each NAME.jov it writes
 * NAME.ENGINE.out, .err and .exit for the engines interp and jvm; the exit file holds the exit
 * status or the outcome.
 *
 * <pre>ExactRun PROFILE DIR NAME...</pre>
 */
public final class ExactRun {

    private ExactRun() {}

    public static void main(String[] args) throws IOException {
        Profile profile = TestData.profile(args[0]);
        Path dir = Path.of(args[1]);
        for (int i = 2; i < args.length; i++) {
            String text = Files.readString(dir.resolve(args[i] + ".jov"), StandardCharsets.ISO_8859_1);
            SourceSet source = SourceSet.of(args[i] + ".jov", text);
            Duration limit = Duration.ofSeconds(60);
            write(dir, args[i] + ".interp", new InterpEngine().run(source, "", List.of(), profile, limit));
            write(dir, args[i] + ".jvm", new JvmEngine().run(source, "", List.of(), profile, limit));
        }
        System.exit(0);
    }

    private static void write(Path dir, String name, RunResult r) throws IOException {
        StringBuilder err = new StringBuilder(r.stderr() == null ? "" : r.stderr());
        for (Diagnostic d : r.diagnostics()) {
            err.append(d.line()).append(':').append(d.column()).append(' ').append(d.message()).append('\n');
        }
        boolean ran = switch (r.outcome()) {
            case REJECTED, TIMEOUT, INTERNAL_ERROR -> false;
            default -> !r.outcome().name().startsWith("UNSUPPORTED");
        };
        text(dir.resolve(name + ".out"), r.stdout() == null ? "" : r.stdout());
        text(dir.resolve(name + ".err"), err.toString());
        text(dir.resolve(name + ".exit"), ran ? Integer.toString(r.exitStatus()) : r.outcome().name());
    }

    private static void text(Path file, String s) throws IOException {
        Files.writeString(file, s, StandardCharsets.ISO_8859_1);
    }
}
