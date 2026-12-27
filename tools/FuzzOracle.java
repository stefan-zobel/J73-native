import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.List;
import org.j73.engine.InterpEngine;
import org.j73.fuzz.ProgramGen;
import org.j73.fuzz.StructureGen;
import org.j73.jvm.JvmEngine;
import org.j73.spi.Diagnostic;
import org.j73.spi.Profile;
import org.j73.spi.RunResult;
import org.j73.spi.SourceSet;
import org.j73.testing.TestData;

/**
 * Runs programs with the interpreter of J73-jvm under the profile j73-64 and records what they do;
 * used by tools/fuzz.py. For each NAME.jov it writes NAME.out, NAME.err and NAME.exit; the exit
 * file holds the exit status, or "rejected", "timeout" or "internal" with the messages in NAME.err.
 * Where the bytecode compiler of J73-jvm translates the program and gives another result than the
 * interpreter, that result is written to NAME.out2, NAME.err2 and NAME.exit2.
 *
 * <pre>
 * FuzzOracle generate DIR A-B     writes the random programs of J73-jvm for these seeds, and records
 * FuzzOracle structure DIR A-B    the same with the programs of its generator StructureGen, whose
 *                                 other source units are POOLn.jov and MODn.jov
 * FuzzOracle record DIR NAME...   records programs that are there
 * </pre>
 *
 * It needs the classes and the test classes of J73-jvm on the class path.
 */
public final class FuzzOracle {

    private FuzzOracle() {}

    public static void main(String[] args) throws IOException {
        Path dir = Path.of(args[1]);
        Profile profile = TestData.profile("j73-64");
        if (args[0].equals("generate")) {
            String[] range = args[2].split("-", 2);
            for (long seed = Long.parseLong(range[0]); seed <= Long.parseLong(range[1]); seed++) {
                String name = "seed" + seed;
                Files.writeString(dir.resolve(name + ".jov"), ProgramGen.generate(seed).text(),
                        StandardCharsets.ISO_8859_1);
                record(dir, name, profile);
            }
        } else if (args[0].equals("structure")) {
            String[] range = args[2].split("-", 2);
            for (long seed = Long.parseLong(range[0]); seed <= Long.parseLong(range[1]); seed++) {
                SourceSet source = StructureGen.generate(seed);
                for (SourceSet.Unit u : source.units()) {
                    Files.writeString(dir.resolve(u.name()), u.text(), StandardCharsets.ISO_8859_1);
                }
                record(dir, "seed" + seed, source, profile);
            }
        } else {
            for (int i = 2; i < args.length; i++) {
                record(dir, args[i], profile);
            }
        }
        System.exit(0);
    }

    private static void record(Path dir, String name, Profile profile) throws IOException {
        String text = Files.readString(dir.resolve(name + ".jov"), StandardCharsets.ISO_8859_1);
        record(dir, name, SourceSet.of(name + ".jov", text), profile);
    }

    private static void record(Path dir, String name, SourceSet source, Profile profile) throws IOException {
        RunResult r = new InterpEngine().run(source, "", List.of(), profile, Duration.ofSeconds(60));
        String exit;
        String err = r.stderr();
        switch (r.outcome()) {
            case REJECTED -> {
                exit = "rejected";
                StringBuilder sb = new StringBuilder();
                for (Diagnostic d : r.diagnostics()) {
                    sb.append(d.line()).append(':').append(d.column()).append(' ').append(d.message()).append('\n');
                }
                err = sb.toString();
            }
            case TIMEOUT -> exit = "timeout";
            case INTERNAL_ERROR -> exit = "internal";
            default -> exit = Integer.toString(r.exitStatus());
        }
        if (r.outcome() == RunResult.Outcome.REJECTED) {
            write(dir.resolve(name + ".out"), "");
            write(dir.resolve(name + ".err"), err);
            write(dir.resolve(name + ".exit"), exit);
            return;
        }
        RunResult c = new JvmEngine().run(source, "", List.of(), profile, Duration.ofSeconds(60));
        if (c.outcome() == r.outcome() && !(c.stdout().equals(r.stdout()) && c.stderr().equals(r.stderr())
                && c.exitStatus() == r.exitStatus())) {
            write(dir.resolve(name + ".out2"), c.stdout());
            write(dir.resolve(name + ".err2"), c.stderr());
            write(dir.resolve(name + ".exit2"), Integer.toString(c.exitStatus()));
        }
        write(dir.resolve(name + ".out"), r.stdout());
        write(dir.resolve(name + ".err"), err);
        write(dir.resolve(name + ".exit"), exit);
    }

    private static void write(Path file, String text) throws IOException {
        Files.writeString(file, text == null ? "" : text, StandardCharsets.ISO_8859_1);
    }
}
