// MDK PS5 step E2: does C# run on the console? Each check logs a line to
// /app0/hello.log (flushed per line, so a crash keeps what came before it),
// riskier checks last. Then it idles; close it from the PS button.

using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

static class Hello
{
    static StreamWriter? log;
    static readonly Stopwatch clock = Stopwatch.StartNew();

    static void Log(string line)
    {
        string text = $"[{clock.Elapsed.TotalMilliseconds,9:F1} ms] {line}";
        lock (clock)
        {
            log?.WriteLine(text);
            log?.Flush();
        }
    }

    static void Check(string name, Func<string> body)
    {
        try
        {
            Log($"{name}: {body()}");
        }
        catch (Exception e)
        {
            Log($"{name}: FAIL {e.GetType().Name}: {e.Message}");
        }
    }

    [ThreadStatic] static int perThread;

    sealed class Finalizable
    {
        public static int Finalized;
        ~Finalizable() => Interlocked.Increment(ref Finalized);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static void MakeGarbage(int count)
    {
        for (int i = 0; i < count; i++)
        {
            _ = new Finalizable();
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static int Thrower(int depth) => depth == 0 ? throw new InvalidOperationException("deep") : Thrower(depth - 1) + 1;

    static int Main(string[] args)
    {
        log = new StreamWriter(new FileStream("/app0/hello.log", FileMode.Create, FileAccess.Write, FileShare.Read));
        Log("MDK PS5 hello 2: C# is running");
        Check("runtime", () => $"{RuntimeInformation.FrameworkDescription}, {RuntimeInformation.OSArchitecture}, 64-bit={Environment.Is64BitProcess}, args={args.Length}");
        Check("cpus", () => Environment.ProcessorCount.ToString());
        Check("time", () => $"{DateTime.UtcNow:O} (utc), tick {Environment.TickCount64}");
        Check("strings", () => string.Join(",", Enumerable.Range(1, 5).Select(i => (i * 1.5).ToString("F2"))));

        Check("exceptions", () =>
        {
            int finallies = 0;
            try
            {
                try { Thrower(20); }
                finally { finallies++; }
            }
            catch (InvalidOperationException e) when (e.Message == "deep")
            {
                return $"OK (caught through 20 frames, finallies={finallies})";
            }
            return "FAIL (not caught)";
        });
        Check("stack trace", () => new StackTrace().FrameCount > 0 ? $"OK ({new StackTrace().FrameCount} frames)" : "FAIL (empty)");

        Check("gc alloc", () =>
        {
            var keep = new List<byte[]>();
            for (int i = 0; i < 64; i++)
            {
                keep.Add(new byte[1 << 20]);
            }
            long held = GC.GetTotalMemory(false);
            keep.Clear();
            GC.Collect();
            GC.WaitForPendingFinalizers();
            return $"OK (held {held >> 20} MiB, after collect {GC.GetTotalMemory(true) >> 20} MiB, gen0 collections {GC.CollectionCount(0)})";
        });
        Check("gc finalizers", () =>
        {
            MakeGarbage(10000);
            GC.Collect();
            GC.WaitForPendingFinalizers();
            return Finalizable.Finalized > 0 ? $"OK ({Finalizable.Finalized} finalized)" : "FAIL (none finalized)";
        });
        Check("gc churn", () =>
        {
            long total = 0;
            for (int i = 0; i < 200_000; i++)
            {
                var s = new string('x', i % 200);
                total += s.Length;
            }
            return $"OK ({total} chars, gen0={GC.CollectionCount(0)} gen1={GC.CollectionCount(1)} gen2={GC.CollectionCount(2)})";
        });

        Check("threads", () =>
        {
            int counter = 0;
            var seen = new int[8];
            var threads = Enumerable.Range(0, 8).Select(n => new Thread(() =>
            {
                perThread = n + 100;
                for (int i = 0; i < 100_000; i++)
                {
                    Interlocked.Increment(ref counter);
                }
                Thread.Sleep(5);
                seen[n] = perThread; // a [ThreadStatic] must still be this thread's
            })).ToList();
            threads.ForEach(t => t.Start());
            threads.ForEach(t => t.Join());
            bool tlsOk = seen.Select((v, n) => v == n + 100).All(x => x);
            return counter == 800_000 && tlsOk ? "OK (8 threads, thread statics per thread)" : $"FAIL (counter={counter}, statics={string.Join(",", seen)})";
        });
        Check("thread pool", () =>
        {
            int sum = 0;
            Parallel.For(0, 1000, i => Interlocked.Add(ref sum, i));
            int fromTask = Task.Run(() => 42).Result;
            return sum == 499500 && fromTask == 42 ? "OK" : $"FAIL (sum={sum}, task={fromTask})";
        });
        Check("gc with threads", () =>
        {
            var tasks = Enumerable.Range(0, 4).Select(_ => Task.Run(() =>
            {
                long n = 0;
                for (int i = 0; i < 100_000; i++)
                {
                    n += new int[i % 64 + 1].Length;
                }
                return n;
            })).ToArray();
            Task.WaitAll(tasks);
            GC.Collect();
            return $"OK (gen2={GC.CollectionCount(2)})";
        });

        Check("files", () =>
        {
            string path = "/app0/hello-test.txt";
            File.WriteAllText(path, "written by C#");
            string back = File.ReadAllText(path);
            if (back != "written by C#")
            {
                return "FAIL (read back differs)";
            }
            string List(string dir)
            {
                var dirs = Directory.GetDirectories(dir).Select(d => Path.GetFileName(d) + "/");
                var files = Directory.GetFiles(dir).Select(f => $"{Path.GetFileName(f)}({new FileInfo(f).Length})");
                return $"{dir}: {string.Join(" ", dirs.Concat(files))}";
            }
            var top = Directory.GetFileSystemEntries("/app0");
            bool named = top.Length > 0 && top.All(e => Path.GetFileName(e).Length > 0);
            return $"{(named ? "OK" : "FAIL (empty listing or names)")} ({top.Length} entries; {List("/app0")}; {List("/app0/sce_sys")})";
        });

        // Hardware faults turned into exceptions: the runtime's signal handlers.
        Check("null reference", () =>
        {
            try
            {
                string? s = args.Length > 99 ? "" : null;
                return $"FAIL (no exception, {s!.Length})";
            }
            catch (NullReferenceException)
            {
                return "OK (SIGSEGV became NullReferenceException)";
            }
        });
        Check("divide by zero", () =>
        {
            try
            {
                int zero = args.Length;
                return $"FAIL (no exception, {10 / zero})";
            }
            catch (DivideByZeroException)
            {
                return "OK (SIGFPE became DivideByZeroException)";
            }
        });

        Log("done: all checks ran");
        int beat = 0;
        while (true)
        {
            Thread.Sleep(1000);
            if (++beat <= 10)
            {
                Log($"alive {beat} s (gc gen0={GC.CollectionCount(0)}, heap {GC.GetTotalMemory(false) >> 10} KiB)");
            }
        }
    }
}
