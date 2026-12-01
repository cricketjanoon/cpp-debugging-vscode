// =====================================================================
//  EXAMPLE 21 - Exceptions: catching them where they are THROWN
// =====================================================================
//
//  THE PROBLEM WITH DEBUGGING IN A CATCH BLOCK
//  -------------------------------------------
//  By the time your `catch` runs, the stack has been UNWOUND. Every
//  frame between the throw and the catch has been destroyed, along with
//  all their local variables. You have an error message and nothing
//  else. The information you need - which input, which iteration, which
//  file descriptor - lived in those frames.
//
//  THE FIX: break on the THROW, not the catch.
//  In VS Code, the BREAKPOINTS panel has checkboxes:
//        [ ] C++: on throw
//        [ ] C++: on catch
//  Tick "on throw" and the debugger stops at the throw statement with
//  the full stack still alive. This is the single most useful exception
//  debugging feature and most people never notice the checkbox.
//
//  Equivalent GDB commands, usable in the DEBUG CONSOLE:
//        -exec catch throw               stop at every throw
//        -exec catch throw std::bad_alloc  (GDB 7.10+) filter by type
//        -exec catch rethrow
//        -exec catch catch               stop when a handler is entered
//        -exec info catch
//
//  WHAT ACTUALLY HAPPENS ON `throw`
//      1. The exception object is allocated (usually on a special
//         emergency heap, not your stack).
//      2. __cxa_throw is called.
//      3. The unwinder walks the stack, consulting .eh_frame tables,
//         running destructors for every local in every frame it passes.
//      4. It finds a matching handler and transfers control.
//
//  Breaking on `__cxa_throw` is the low-level version of "catch throw"
//  and works even without exception support in your debugger front end:
//        -exec break __cxa_throw
//
//  THINGS THAT WILL BITE YOU
//    - An exception escaping a destructor during unwinding calls
//      std::terminate. That is why destructors must not throw.
//    - An exception escaping a thread's entry function calls
//      std::terminate. Catch everything at the top of every thread.
//    - noexcept is a promise. Breaking it calls std::terminate
//      immediately - no unwinding, no catch.
//    - A throw with no handler calls std::terminate via
//      std::unexpected/abort. You get SIGABRT, which under a debugger
//      is still catchable.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <stdexcept>
#include <memory>
#include <exception>

// ---------------------------------------------------------------------
//  A custom exception hierarchy, as a real project would have.
// ---------------------------------------------------------------------
class ConfigError : public std::runtime_error {
public:
    ConfigError(std::string key, std::string detail)
        : std::runtime_error("config error for '" + key + "': " + detail),
          key_(std::move(key)), detail_(std::move(detail)) {}

    const std::string& key()    const { return key_; }
    const std::string& detail() const { return detail_; }
private:
    std::string key_, detail_;
};

class ParseError : public ConfigError {
public:
    ParseError(std::string key, std::string value, std::size_t line)
        : ConfigError(std::move(key), "cannot parse '" + value + "'"),
          value_(std::move(value)), line_(line) {}
    std::size_t line() const { return line_; }
private:
    std::string value_;
    std::size_t line_;
};

// ---------------------------------------------------------------------
//  A deep call chain. The interesting state is in the MIDDLE frames,
//  which is exactly what the catch block cannot see.
// ---------------------------------------------------------------------
int parse_int(const std::string& key, const std::string& value,
              std::size_t line_number)
{
    // <<< the THROW site >>>
    // With "C++: on throw" ticked you stop HERE, with `key`, `value`
    // and `line_number` all visible, plus every caller's locals.
    try {
        std::size_t pos = 0;
        int result = std::stoi(value, &pos);
        if (pos != value.size())
            throw ParseError(key, value, line_number);
        return result;
    } catch (const std::invalid_argument&) {
        throw ParseError(key, value, line_number);
    } catch (const std::out_of_range&) {
        throw ParseError(key, value, line_number);
    }
}

struct Settings {
    int max_connections = 0;
    int timeout_ms      = 0;
    int worker_threads  = 0;
};

Settings build_settings(const std::map<std::string, std::string>& raw,
                        std::size_t& current_line)
{
    Settings s;
    current_line = 1;
    s.max_connections = parse_int("max_connections",
                                  raw.at("max_connections"), current_line);
    current_line = 2;
    s.timeout_ms      = parse_int("timeout_ms",
                                  raw.at("timeout_ms"), current_line);
    current_line = 3;
    s.worker_threads  = parse_int("worker_threads",
                                  raw.at("worker_threads"), current_line);
    return s;
}

Settings load_config(const std::string& profile)
{
    std::map<std::string, std::string> raw{
        { "max_connections", "256" },
        { "timeout_ms",      "5000" },
        { "worker_threads",  profile == "broken" ? "eight" : "8" },
    };

    std::size_t line = 0;
    return build_settings(raw, line);
}

// ---------------------------------------------------------------------
//  RAII vs manual cleanup under an exception.
// ---------------------------------------------------------------------
struct Guard {
    std::string name;
    explicit Guard(std::string n) : name(std::move(n))
    { std::cout << "    acquire " << name << '\n'; }
    ~Guard()
    { std::cout << "    release " << name << "   (ran during unwinding)\n"; }
};

void demonstrate_unwinding()
{
    std::cout << "\n--- stack unwinding runs destructors ---\n";
    Guard outer("outer-lock");
    {
        Guard inner("inner-file");
        auto heap = std::make_unique<Guard>("heap-buffer");

        // Raw `new` here would LEAK. The unique_ptr does not.
        // Guard* leaked = new Guard("leaked");

        // <<< BREAKPOINT >>> on the throw below, or just tick
        // "C++: on throw" and press F5.
        throw std::runtime_error("something went wrong deep inside");
    }
}

// ---------------------------------------------------------------------
//  Exception chaining with std::nested_exception - how to keep the
//  context from every layer instead of losing it.
// ---------------------------------------------------------------------
void layer_three() { throw std::runtime_error("disk read failed: EIO"); }

void layer_two()
{
    try { layer_three(); }
    catch (...) { std::throw_with_nested(
        std::runtime_error("while reading segment 42")); }
}

void layer_one()
{
    try { layer_two(); }
    catch (...) { std::throw_with_nested(
        std::runtime_error("while opening database 'orders'")); }
}

void print_nested(const std::exception& e, int depth = 0)
{
    std::cout << std::string(depth * 2 + 4, ' ') << "-> " << e.what() << '\n';
    try { std::rethrow_if_nested(e); }
    catch (const std::exception& inner) { print_nested(inner, depth + 1); }
    catch (...) {}
}

// ---------------------------------------------------------------------
//  The terminate cases.
// ---------------------------------------------------------------------
void throwing_noexcept() noexcept
{
    // A noexcept function that throws calls std::terminate IMMEDIATELY.
    // No unwinding happens, so no destructors run and the stack is
    // intact when you catch SIGABRT in the debugger - which is actually
    // convenient.
    // throw std::runtime_error("boom");    // uncomment to try it
}

int main()
{
    std::cout << "=== 1. the happy path ===\n";
    {
        Settings s = load_config("normal");
        std::cout << "  max_connections=" << s.max_connections
                  << " timeout_ms=" << s.timeout_ms
                  << " worker_threads=" << s.worker_threads << '\n';
    }

    std::cout << "\n=== 2. the failing path ===\n";
    std::cout << "  (tick 'C++: on throw' in the BREAKPOINTS panel and\n"
                 "   restart to stop at the throw with the full stack)\n";
    try {
        Settings s = load_config("broken");
        (void)s;
    } catch (const ParseError& e) {
        // By the time you are here, parse_int's and build_settings'
        // frames are GONE. All you have is what the exception carries.
        // That is why a well-designed exception type carries context.
        std::cout << "  caught ParseError: " << e.what()
                  << "\n    key=" << e.key()
                  << " line=" << e.line() << '\n';
    } catch (const ConfigError& e) {
        std::cout << "  caught ConfigError: " << e.what() << '\n';
    } catch (const std::exception& e) {
        std::cout << "  caught std::exception: " << e.what() << '\n';
    }

    std::cout << "\n=== 3. catch ordering matters ===\n";
    std::cout << "  catch blocks are tried IN ORDER, not by best match.\n"
                 "  A `catch (const std::exception&)` placed first would\n"
                 "  swallow ParseError. GCC warns: -Wexceptions.\n";

    try { demonstrate_unwinding(); }
    catch (const std::exception& e) {
        std::cout << "    caught: " << e.what() << '\n';
    }

    std::cout << "\n=== 4. nested exceptions keep the whole story ===\n";
    try { layer_one(); }
    catch (const std::exception& e) { print_nested(e); }

    throwing_noexcept();

    std::cout << "\n=== 5. an uncaught exception ===\n";
    std::cout << "  (uncomment the throw in main to see std::terminate;\n"
                 "   under the debugger you get SIGABRT with the stack\n"
                 "   still showing __cxa_throw -> std::terminate)\n";
    // throw std::logic_error("nobody will catch me");

    return 0;
}
