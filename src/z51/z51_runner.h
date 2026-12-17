/*
 * z51/z51_runner.h - The runner of files through external commands (D-102), z51c's and the IDE's:
 * z51_set_runner(r, z51_runner_run, runner).
 *
 * A command is looked for in the project's tools/, then RIDE51's tools/, then the PATH (written
 * without .exe). Each word after its program that names a file or folder is an input (D-133):
 * the command gets its whole path. The first command's standard input is none; each next one
 * reads the last one's output. They run in the project's folder. Each output is kept in the
 * cache's folder by the commands' words and their inputs' content (the IDE's editor and its
 * builds share them); a runner that refuses (z51c's --symbols, the editor's in a project not
 * trusted, D-114) reads them from there and runs nothing.
 */
#ifndef Z51_RUNNER_H
#define Z51_RUNNER_H

#include "z51/z51.h"

CORE_EXTERN_C_BEGIN

typedef struct Z51CommandRunner Z51CommandRunner;

/* project: its folder (NULL: the current one); tools: RIDE51's tools/ (NULL: none); cache: the
 * folder the outputs are kept in, and the chain's files (made when needed); refuse: NULL runs the
 * commands, else nothing runs and an output not in the cache is the error "<program>: <refuse>". */
Z51CommandRunner *z51_runner_create(const char *project, const char *tools, const char *cache,
                                    const char *refuse);
void z51_runner_destroy(Z51CommandRunner *runner);

/* The Z51Runner: `user` the Z51CommandRunner. */
char *z51_runner_run(void *user, const Z51Command *c, size_t *length, char **error);

/* The inputs found, files and folders (a build's dependencies). */
size_t z51_runner_input_count(const Z51CommandRunner *runner);
const char *z51_runner_input(const Z51CommandRunner *runner, size_t i);

CORE_EXTERN_C_END

#endif
