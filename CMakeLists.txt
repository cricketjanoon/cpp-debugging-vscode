# =====================================================================
#  debugging_notes - build system for the VS Code C++ debugging tutorial
# =====================================================================
#
#  WHY A BUILD SYSTEM AT ALL?
#  --------------------------
#  A debugger is useless without *debug information*. Debug info is the
#  map that connects machine instructions back to your source lines,
#  variable names and types. It is produced by the compiler only when
#  you ask for it (-g) and it is destroyed by optimisation (-O2) which
#  reorders, merges and deletes code.
#
#  Every target here is therefore built with:
#      -g3   full debug info, including macro definitions
#      -O0   no optimisation at all, so "step" goes line by line
#      -fno-omit-frame-pointer   keeps call stacks walkable
#
#  Exception: example 28 deliberately builds an optimised copy so you
#  can *see* what debugging an -O2 binary feels like.
# =====================================================================

cmake_minimum_required(VERSION 3.16)
project(debugging_notes CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Always produce a debuggable build unless the user insists otherwise.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "" FORCE)
endif()

# One predictable place for every binary: build/bin/<example-name>
# launch.json relies on this layout.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Export compile_commands.json so the VS Code C/C++ extension gets
# perfect IntelliSense without you configuring include paths by hand.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_compile_options(-g3 -O0 -Wall -Wextra -fno-omit-frame-pointer)

find_package(Threads REQUIRED)

# ---------------------------------------------------------------------
# Detect which sanitizers actually work on this machine.
#
# GCC ships the -fsanitize=* *flags* with the compiler, but the runtime
# *libraries* (libasan, libubsan, libtsan) are separate packages on
# RHEL/CentOS/Fedora. If they are missing, linking fails with
# "cannot find /usr/lib64/libasan.so.5". We probe for that here so the
# build degrades gracefully instead of exploding.
# ---------------------------------------------------------------------
include(CheckCXXSourceCompiles)

function(probe_sanitizer FLAG OUTVAR)
  set(CMAKE_REQUIRED_FLAGS "${FLAG}")
  set(CMAKE_REQUIRED_LINK_OPTIONS "${FLAG}")
  check_cxx_source_compiles("int main(){return 0;}" ${OUTVAR})
  set(${OUTVAR} ${${OUTVAR}} PARENT_SCOPE)
endfunction()

probe_sanitizer("-fsanitize=address"   HAVE_ASAN)
probe_sanitizer("-fsanitize=undefined" HAVE_UBSAN)
probe_sanitizer("-fsanitize=thread"    HAVE_TSAN)

foreach(_s ASAN UBSAN TSAN)
  if(HAVE_${_s})
    set(${_s}_STATUS "available")
  else()
    set(${_s}_STATUS "NOT INSTALLED")
  endif()
endforeach()

if(NOT HAVE_ASAN OR NOT HAVE_UBSAN OR NOT HAVE_TSAN)
  message(WARNING
    "\n"
    "=====================================================================\n"
    " Some sanitizer runtimes are missing on this machine.\n"
    "   AddressSanitizer   : ${ASAN_STATUS}\n"
    "   UndefinedBehaviour : ${UBSAN_STATUS}\n"
    "   ThreadSanitizer    : ${TSAN_STATUS}\n"
    "\n"
    " Install them with:\n"
    "     sudo dnf install -y libasan libubsan libtsan liblsan\n"
    " (Debian/Ubuntu: they ship inside the gcc package already.)\n"
    "\n"
    " Everything still builds without them. The '<example>_san' targets\n"
    " are simply skipped, and the READMEs show you the Valgrind route\n"
    " instead - Valgrind needs no special build flags at all.\n"
    "=====================================================================\n")
endif()

# ---------------------------------------------------------------------
# add_example(<dir> [SAN asan|ubsan|tsan] [FLAGS ...] [THREADS])
#
#   Builds examples/<dir>/main.cpp into build/bin/<dir>
#   If SAN is given and that sanitizer is available, additionally builds
#   build/bin/<dir>_san with the sanitizer turned on.
#
#   The two-binary trick matters: you want to compare "what the bug looks
#   like in a normal build" (usually: nothing, or a confusing crash far
#   from the cause) against "what the sanitizer says" (usually: the exact
#   line, with the allocation and free stacks attached).
# ---------------------------------------------------------------------
function(add_example DIR)
  cmake_parse_arguments(E "THREADS" "SAN" "FLAGS" ${ARGN})

  set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/examples/${DIR}/main.cpp)
  if(NOT EXISTS ${SRC})
    message(FATAL_ERROR "missing source: ${SRC}")
  endif()

  add_executable(${DIR} ${SRC})
  if(E_FLAGS)
    target_compile_options(${DIR} PRIVATE ${E_FLAGS})
  endif()
  if(E_THREADS)
    target_link_libraries(${DIR} PRIVATE Threads::Threads)
  endif()

  if(E_SAN)
    set(_ok FALSE)
    if(E_SAN STREQUAL "asan"  AND HAVE_ASAN)
      set(_ok TRUE)
      set(_flags -fsanitize=address -fno-omit-frame-pointer)
    elseif(E_SAN STREQUAL "ubsan" AND HAVE_UBSAN)
      set(_ok TRUE)
      # -fno-sanitize-recover makes UBSan *abort* instead of printing and
      # continuing, so the debugger stops right at the faulty line.
      set(_flags -fsanitize=undefined -fno-sanitize-recover=all)
    elseif(E_SAN STREQUAL "tsan" AND HAVE_TSAN)
      set(_ok TRUE)
      set(_flags -fsanitize=thread)
    endif()

    if(_ok)
      add_executable(${DIR}_san ${SRC})
      target_compile_options(${DIR}_san PRIVATE ${_flags} ${E_FLAGS})
      target_link_options(${DIR}_san PRIVATE ${_flags})
      target_link_libraries(${DIR}_san PRIVATE Threads::Threads)
      list(APPEND SAN_TARGETS ${DIR}_san)
      set(SAN_TARGETS ${SAN_TARGETS} PARENT_SCOPE)
    endif()
  endif()
endfunction()

# ---------------------------------------------------------------------
#  The examples, in teaching order.
# ---------------------------------------------------------------------
add_example(01_breakpoints_basics)
add_example(02_stepping_and_call_stack)
add_example(03_conditional_breakpoints_logpoints)
add_example(04_watch_and_expressions)
add_example(05_off_by_one_loop)
add_example(06_pointers_and_memory_view)
add_example(07_null_and_dangling_pointers        SAN asan)
add_example(08_stack_vs_heap_lifetime            SAN asan)
add_example(09_data_breakpoints_watchpoints)
add_example(10_buffer_overflow                   SAN asan)
add_example(11_use_after_free                    SAN asan)
add_example(12_memory_leak                       SAN asan)
add_example(13_uninitialized_memory)
add_example(14_integer_overflow                  SAN ubsan)
add_example(15_floating_point_surprises)
add_example(16_stl_containers_pretty_printers)
add_example(17_iterator_invalidation             SAN asan)
add_example(18_polymorphism_vtable_slicing)
add_example(19_copy_move_semantics)
add_example(20_smart_pointers_and_cycles         SAN asan)
add_example(21_exceptions_and_break_on_throw)
add_example(22_recursion_and_stack_overflow)
add_example(23_data_race                         SAN tsan THREADS)
add_example(24_deadlock                          SAN tsan THREADS)
add_example(25_condvar_lost_wakeup               SAN tsan THREADS)
add_example(26_attach_to_process                 THREADS)
add_example(27_core_dump_postmortem)
add_example(28_optimized_build)
add_example(29_args_env_stdin_io)
add_example(30_gdb_console_power_tools           THREADS)

# Example 17 also gets a libstdc++ *debug mode* build. -D_GLIBCXX_DEBUG swaps
# std::vector & friends for checked versions that abort with an English
# message on iterator invalidation. It is ABI-incompatible, so it needs its
# own target rather than an extra flag on an existing one.
add_executable(17_iterator_invalidation_dbg examples/17_iterator_invalidation/main.cpp)
target_compile_definitions(17_iterator_invalidation_dbg PRIVATE _GLIBCXX_DEBUG)

# Example 28 needs a second, *optimised* copy of the very same source so
# you can single-step both and watch the difference.
add_executable(28_optimized_build_opt examples/28_optimized_build/main.cpp)
target_compile_options(28_optimized_build_opt PRIVATE -O2 -g3)

message(STATUS "debugging_notes: binaries will land in ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
