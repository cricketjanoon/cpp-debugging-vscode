// =====================================================================
//  EXAMPLE 29 - Program arguments, environment, stdin, files and exit
//               codes: configuring a debug session properly
// =====================================================================
//
//  THE BORING PART THAT BLOCKS EVERYTHING
//  --------------------------------------
//  Half of all "the debugger does not work" problems are really:
//
//      - the program needs arguments and launch.json has none
//      - the working directory is wrong, so it cannot find its files
//      - it reads stdin and the debug console cannot provide a terminal
//      - it needs an environment variable that your shell has and
//        VS Code's debug session does not
//      - the output is buffered and the crash swallowed it
//
//  None of these are interesting. All of them cost hours if you do not
//  know the knobs.
//
//  THE launch.json FIELDS
//
//    "args": ["--mode", "sum", "7", "11"]
//        Each element is ONE argv entry. Do NOT write
//        "args": ["--mode sum"] - that is a single argument containing
//        a space, which is almost never what you want.
//
//    "cwd": "${workspaceFolder}/examples/29_args_env_stdin_io"
//        Relative paths inside your program resolve against this.
//        If your program says "config.yaml not found" under the
//        debugger but works from the shell, this is why.
//
//    "environment": [ { "name": "LOG_LEVEL", "value": "debug" } ]
//        Added to the inherited environment. VS Code does NOT
//        automatically get your shell's exports from .bashrc.
//
//    "envFile": "${workspaceFolder}/.env"
//        Load many variables from a file instead.
//
//    "console": "integratedTerminal"
//        THE IMPORTANT ONE. The default ("internalConsole") gives your
//        program NO terminal, so reading std::cin fails immediately.
//        Set this whenever your program is interactive.
//        Options: internalConsole | integratedTerminal | externalTerminal
//
//    "stopAtEntry": true
//        Break on the first line of main, before anything runs. Perfect
//        for inspecting argc/argv and the environment.
//
//  REDIRECTING STDIN FROM A FILE
//  cppdbg has no "stdin file" option. Two ways round it:
//      1. "args": ["<", "input.txt"]   does NOT work (no shell involved)
//      2. Use a shell wrapper:
//             "program": "/bin/sh",
//             "args": ["-c", "exec ./build/bin/prog < input.txt"]
//         ...but you lose symbol loading. Better:
//      3. "miDebuggerArgs" or a setupCommand:
//             { "text": "run < input.txt" }   (not reliable with MI)
//      4. BEST: make your program accept a filename argument too, and
//         use that under the debugger. Designing for testability is
//         designing for debuggability.
//
//  OUTPUT BUFFERING - the silent killer
//  When stdout is a pipe (which it is in the debug console), the C
//  library buffers it in 4 KB blocks. If the program crashes, the
//  buffer is lost and your last printouts never appear - making the
//  crash look like it happened EARLIER than it did.
//      std::cerr   is unbuffered   -> use it for debug output
//      std::endl   flushes         -> '\n' does not
//      setvbuf(stdout, nullptr, _IONBF, 0)   disables buffering
//      "console": "integratedTerminal" gives a real TTY -> line buffered
// =====================================================================

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <map>
#include <cstdlib>
#include <cstdio>
#include <unistd.h>

extern char** environ;

// ---------------------------------------------------------------------
//  A tiny argument parser with a bug you will find with "stopAtEntry".
// ---------------------------------------------------------------------
struct Config {
    std::string          mode      = "none";
    std::vector<long>    numbers;
    std::string          input_file;
    bool                 verbose   = false;
    int                  log_level = 0;
};

static Config parse_args(int argc, char** argv, std::vector<std::string>& errors)
{
    Config cfg;

    // <<< BREAKPOINT >>> here, or set "stopAtEntry": true.
    // In the DEBUG CONSOLE:
    //     -exec p argc
    //     -exec p argv[0]
    //     -exec p *argv@argc          <- the whole array at once!
    // That @ syntax is the single most useful thing for argv.
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--mode" && i + 1 < argc) {
            cfg.mode = argv[++i];
        } else if (arg == "--file" && i + 1 < argc) {
            cfg.input_file = argv[++i];
        } else if (arg == "--verbose" || arg == "-v") {
            cfg.verbose = true;
        } else if (arg.rfind("--", 0) == 0) {
            errors.push_back("unknown option: " + arg);
        } else {
            // THE BUG: std::stol throws on non-numeric input, and this
            // does not catch it. Run with an argument like "oops" and
            // watch it terminate. Tick "C++: on throw" (example 21) to
            // stop at the throw with `arg` visible.
            cfg.numbers.push_back(std::stol(arg));
        }
    }
    return cfg;
}

// ---------------------------------------------------------------------
//  Environment access, with the usual trap: getenv returns nullptr.
// ---------------------------------------------------------------------
static std::string env_or(const char* name, const std::string& fallback)
{
    const char* v = std::getenv(name);
    // Forgetting this null check is one of the most common crashes in
    // C++ startup code. getenv returns nullptr, and
    // std::string(nullptr) is undefined behaviour.
    return v ? std::string(v) : fallback;
}

int main(int argc, char** argv)
{
    // -----------------------------------------------------------------
    //  1. ARGUMENTS
    // -----------------------------------------------------------------
    std::cout << "=== arguments ===\n";
    std::cout << "  argc = " << argc << '\n';
    for (int i = 0; i < argc; ++i)
        std::cout << "  argv[" << i << "] = \"" << argv[i] << "\"\n";
    std::cout << "  argv[" << argc << "] = "
              << (argv[argc] == nullptr ? "nullptr (always)" : "?!") << '\n';

    std::vector<std::string> errors;
    Config cfg = parse_args(argc, argv, errors);

    std::cout << "\n  parsed: mode=" << cfg.mode
              << " verbose=" << cfg.verbose
              << " numbers=[";
    for (std::size_t i = 0; i < cfg.numbers.size(); ++i)
        std::cout << (i ? "," : "") << cfg.numbers[i];
    std::cout << "]\n";
    for (const std::string& e : errors) std::cout << "  error: " << e << '\n';

    // -----------------------------------------------------------------
    //  2. WORKING DIRECTORY
    // -----------------------------------------------------------------
    std::cout << "\n=== working directory ===\n";
    char cwd[4096];
    if (getcwd(cwd, sizeof cwd)) std::cout << "  cwd = " << cwd << '\n';
    std::cout << "  (relative paths resolve against this. If your program\n"
                 "   cannot find its config under the debugger but can from\n"
                 "   the shell, set \"cwd\" in launch.json.)\n";

    // Prove it by reading a file next to the source.
    std::ifstream f("sample_input.txt");
    if (f) {
        std::string line;
        std::getline(f, line);
        std::cout << "  read sample_input.txt: first line = \"" << line << "\"\n";
    } else {
        std::cout << "  could NOT open sample_input.txt - wrong cwd!\n";
    }

    // -----------------------------------------------------------------
    //  3. ENVIRONMENT
    // -----------------------------------------------------------------
    std::cout << "\n=== environment ===\n";
    std::cout << "  TUTORIAL_LOG_LEVEL = "
              << env_or("TUTORIAL_LOG_LEVEL", "(unset)") << '\n';
    std::cout << "  TUTORIAL_USER      = "
              << env_or("TUTORIAL_USER", "(unset)") << '\n';
    std::cout << "  HOME               = " << env_or("HOME", "(unset)") << '\n';
    std::cout << "  PATH (first 60)    = "
              << env_or("PATH", "").substr(0, 60) << "...\n";

    int env_count = 0;
    for (char** e = environ; *e; ++e) ++env_count;
    std::cout << "  total variables    = " << env_count << '\n';
    std::cout << "  (inspect them all in the debugger with:\n"
                 "     -exec p *environ@" << env_count << ")\n";

    // -----------------------------------------------------------------
    //  4. STDIN
    // -----------------------------------------------------------------
    std::cout << "\n=== stdin ===\n";
    bool interactive = isatty(STDIN_FILENO);
    std::cout << "  isatty(stdin) = " << interactive
              << (interactive ? "  (a real terminal)"
                              : "  (a pipe/file - or no terminal at all)")
              << '\n';

    if (cfg.mode == "interactive") {
        std::cout << "  type a line and press Enter: " << std::flush;
        std::string line;
        if (std::getline(std::cin, line)) {
            std::cout << "  you typed: \"" << line << "\" ("
                      << line.size() << " chars)\n";
        } else {
            std::cout << "  getline FAILED - there is no terminal.\n"
                         "  Set \"console\": \"integratedTerminal\" in\n"
                         "  launch.json and try again.\n";
        }
    } else {
        std::cout << "  (run with --mode interactive to test stdin)\n";
    }

    // -----------------------------------------------------------------
    //  5. OUTPUT BUFFERING - demonstrate the trap
    // -----------------------------------------------------------------
    std::cout << "\n=== output buffering ===\n";
    std::printf("  printf without a newline, then an immediate crash, would");
    std::printf(" be LOST when stdout is a pipe.\n");
    std::cout << "  std::cout buffers too. std::endl flushes; '\\n' does not.\n";
    std::cerr << "  std::cerr is UNBUFFERED - this line survives any crash.\n";
    std::cout << "  Rules: use std::cerr for debug output, or call\n"
                 "         setvbuf(stdout, nullptr, _IONBF, 0) at startup,\n"
                 "         or use \"console\": \"integratedTerminal\".\n";

    // -----------------------------------------------------------------
    //  6. EXIT CODE
    // -----------------------------------------------------------------
    int exit_code = 0;
    if (cfg.mode == "sum") {
        long total = 0;
        for (long n : cfg.numbers) total += n;
        std::cout << "\n=== result ===\n  sum = " << total << '\n';
        exit_code = (total > 0) ? 0 : 2;
    } else if (!errors.empty()) {
        exit_code = 1;
    }

    std::cout << "\nexiting with code " << exit_code << '\n';
    std::cout << "  (the shell reads it with: echo $?)\n"
                 "  (in GDB: `-exec info inferiors`, or just watch the\n"
                 "   DEBUG CONSOLE's 'exited with code' line)\n";
    std::cout.flush();
    return exit_code;
}
