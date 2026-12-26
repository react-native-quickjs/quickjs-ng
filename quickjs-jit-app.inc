/*
 * Code compiled ahead of time: making it inside an app, which has no end of a run and no environment. See JS_StartJITTraining.
 */
#if !defined(_WIN32)
#include <sys/wait.h>
#endif

const char *JS_GetJITBuildID(void)
{
#ifdef QJS_JIT_BUILD_ID
    return QJS_JIT_BUILD_ID;
#else
    return "";
#endif
}

int JS_GetJITUnitState(JSRuntime *rt)
{
    const JSJit *J = rt->jit;

    if (&qjs_jit_unit == NULL)
        return 0;
    return J != NULL && J->image != NULL && J->image->unit != NULL && J->image->ready != 2 ? 1 : -1;
}

#if QJS_JIT_AHEAD || defined(_WIN32)
int JS_StartJITTraining(JSRuntime *rt, const char *lessons) { return -1; }
int JS_LoadJITCode(JSRuntime *rt, const char *path) { return -1; }
int JS_WriteJITCode(JSRuntime *rt, const char *path) { return -1; }
int JS_WriteJITLessons(JSRuntime *rt, const char *path) { return -1; }
#else
int JS_StartJITTraining(JSRuntime *rt, const char *lessons)
{
    JSJit *J = rt->jit;

    if (J == NULL || J->save != NULL || J->image != NULL || J->threaded || !list_empty(&rt->context_list))
        return -1;
    if ((J->save = calloc(1, sizeof(*J->save))) == NULL)
        return -1;
    if (lessons != NULL)
        J->save->lessons = strdup(lessons);
    J->save->links = 1;
    J->save->J = J;
    J->count = 1;
    J->sync = 1;
    return 0;
}

int JS_LoadJITCode(JSRuntime *rt, const char *path)
{
    JSJit *J = rt->jit;
    int fd;

    if (J == NULL || J->save != NULL || J->image != NULL || !list_empty(&rt->context_list) || (fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
        return -1;
    J->image = calloc(1, sizeof(*J->image));
    if (J->image != NULL) {
        J->image->rt = rt;
        if (im_map(J, J->image, fd)) {
            J->image->only = 1;
            J->ahead = 1;
            J->image->les = calloc(IM_LESSONS, sizeof(JSImLesson));
        } else {
            J->image->h = NULL;
            free(J->image->atom);
            J->image->atom = NULL;
            im_unmap(J);
        }
    }
    close(fd);
    return J->image != NULL ? 0 : -1;
}

/* Making the code changes the counts the run goes on with, so it is done in a copy of the process. There, only this thread exists. */
int JS_WriteJITCode(JSRuntime *rt, const char *path)
{
    JSJit *J = rt->jit;
    int st;
    pid_t pid;

    if (J == NULL || J->save == NULL || J->threaded)
        return -1;
    pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        J->save->out = path;
        _exit(im_build_file(rt) == 0 ? 0 : 1);
    }
    while (waitpid(pid, &st, 0) < 0)
        if (errno != EINTR)
            return -1;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

int JS_WriteJITLessons(JSRuntime *rt, const char *path)
{
    JSJit *J = rt->jit;
    size_t n = strlen(path) + 8;
    char *tmp;
    int ok;

    if (J == NULL || J->image == NULL || J->image->les == NULL || (tmp = malloc(n)) == NULL)
        return -1;
    snprintf(tmp, n, "%s.tmp", path);
    ok = im_lessons_write(J->image, tmp, "w") == 0 && rename(tmp, path) == 0;
    free(tmp);
    return ok ? 0 : -1;
}
#endif
