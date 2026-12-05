#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdint.h>

#define MAXJ 256
#define MAXB 64
#define MAXD 64
#define MAXJB 8
#define NAMELEN 64

enum { ST_WAIT, ST_RUN, ST_DONE, ST_FAIL };

typedef struct {
    char name[NAMELEN];
    char *cmd;
    char depnames[MAXD][NAMELEN];
    int deps[MAXD], ndeps;
    char barnames[MAXJB][NAMELEN];
    int bars[MAXJB], nbars;
    int state;
    pid_t pid;
    int indeg_dependents;
} Job;

typedef struct {
    char name[NAMELEN];
    int total;
    pthread_barrier_t bar;
} Barrier;

static Job jobs[MAXJ]; static int nj = 0;
static Barrier bars[MAXB]; static int nb = 0;
static int max_parallel = 0;
static volatile sig_atomic_t got_sigint = 0;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t logmu = PTHREAD_MUTEX_INITIALIZER;
static sem_t slots;
static int done_cnt = 0, failed = 0, aborted = 0;
static time_t t0;

static void die(const char *fmt, ...) __attribute__((noreturn, format(printf,1,2)));
static void die(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "Ошибка: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static void logf_(const char *fmt, ...) {
    char buf[4600];
    int n = snprintf(buf, sizeof buf, "[%3lds] ", (long)(time(NULL) - t0));
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf + n, sizeof buf - n, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&logmu);
    printf("%s\n", buf);
    fflush(stdout);
    pthread_mutex_unlock(&logmu);
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static void copy_name(char *dst, const char *src) {
    if (strlen(src) >= NAMELEN) die("слишком длинное имя '%s'", src);
    strcpy(dst, src);
}

static int find_job(const char *n) {
    for (int i = 0; i < nj; i++) if (!strcmp(jobs[i].name, n)) return i;
    return -1;
}
static int find_bar(const char *n) {
    for (int i = 0; i < nb; i++) if (!strcmp(bars[i].name, n)) return i;
    return -1;
}

static int split_list(char *s, char out[][NAMELEN], int max) {
    int n = 0;
    char *tok = strtok(s, ", \t");
    while (tok != NULL) {
        if (n >= max) {
            die("слишком длинный список");
        }
        copy_name(out[n], tok);
        n += 1;
        tok = strtok(NULL, ", \t");
    }
    return n;
}

static void parse_ini(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) die("не могу открыть '%s': %s", path, strerror(errno));

    enum { S_NONE, S_SETTINGS, S_JOB, S_BAR } sec = S_NONE;
    int cur = -1;
    char line[4096];
    int ln = 0;

    while (fgets(line, sizeof line, f)) {
        ln++;
        char *s = trim(line);
        if (!*s || *s == ';' || *s == '#') continue;

        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e) die("строка %d: нет ']'", ln);
            *e = 0; s++;
            s = trim(s);
            if (!strcmp(s, "settings")) { sec = S_SETTINGS; }
            else if (!strncmp(s, "job:", 4)) {
                char *n = trim(s + 4);
                if (!*n) die("строка %d: пустое имя джобы", ln);
                if (find_job(n) >= 0) die("строка %d: дублирование джобы '%s'", ln, n);
                if (nj >= MAXJ) die("слишком много джоб (макс %d)", MAXJ);
                cur = nj++;
                copy_name(jobs[cur].name, n);
                sec = S_JOB;
            } else if (!strncmp(s, "barrier:", 8)) {
                char *n = trim(s + 8);
                if (!*n) die("строка %d: пустое имя барьера", ln);
                if (find_bar(n) >= 0) die("строка %d: дублирование барьера '%s'", ln, n);
                if (nb >= MAXB) die("слишком много барьеров");
                copy_name(bars[nb].name, n);
                nb++;
                sec = S_BAR;
            } else die("строка %d: неизвестная секция [%s]", ln, s);
            continue;
        }

        char *eq = strchr(s, '=');
        if (!eq) die("строка %d: ожидается key = value", ln);
        *eq = 0;
        char *key = trim(s), *val = trim(eq + 1);
        if (strcmp(key, "command") != 0) {
            char *c = strstr(val, " ;");
            if (c) { *c = 0; val = trim(val); }
        }

        if (sec == S_SETTINGS) {
            if (!strcmp(key, "max_parallel")) {
                max_parallel = atoi(val);
                if (max_parallel <= 0) die("строка %d: max_parallel должен быть > 0", ln);
            } else die("строка %d: неизвестный параметр '%s'", ln, key);
        } else if (sec == S_JOB) {
            Job *j = &jobs[cur];
            if (!strcmp(key, "command")) {
                free(j->cmd);
                j->cmd = strdup(val);
            } else if (!strcmp(key, "deps")) {
                j->ndeps = split_list(val, j->depnames, MAXD);
            } else if (!strcmp(key, "barrier")) {
                j->nbars = split_list(val, j->barnames, MAXJB);
            } else die("строка %d: неизвестный параметр '%s' в job", ln, key);
        } else if (sec == S_BAR) {
            die("строка %d: секция барьера не имеет параметров", ln);
        } else die("строка %d: параметр вне секции", ln);
    }
    fclose(f);
}

static void resolve(void) {
    if (nj == 0) die("в конфиге нет ни одной джобы");
    for (int i = 0; i < nb; i++) bars[i].total = 0;
    for (int i = 0; i < nj; i++) jobs[i].indeg_dependents = 0;

    for (int i = 0; i < nj; i++) {
        Job *j = &jobs[i];
        if (!j->cmd || !*j->cmd) die("у джобы '%s' не задан command", j->name);
        for (int k = 0; k < j->ndeps; k++) {
            int d = find_job(j->depnames[k]);
            if (d < 0) die("джоба '%s': неизвестная зависимость '%s'", j->name, j->depnames[k]);
            if (d == i) die("джоба '%s' зависит от самой себя", j->name);
            for (int m = 0; m < k; m++)
                if (j->deps[m] == d) die("джоба '%s': зависимость '%s' указана дважды", j->name, j->depnames[k]);
            j->deps[k] = d;
            jobs[d].indeg_dependents++;
        }
        for (int k = 0; k < j->nbars; k++) {
            int b = find_bar(j->barnames[k]);
            if (b < 0) die("джоба '%s': барьер '%s' не объявлен", j->name, j->barnames[k]);
            for (int m = 0; m < k; m++)
                if (j->bars[m] == b) die("джоба '%s': барьер '%s' указан дважды", j->name, j->barnames[k]);
            j->bars[k] = b;
            bars[b].total++;
        }
        for (int a = 1; a < j->nbars; a++) {
            int v = j->bars[a]; 
            int p = a - 1;
            while (p >= 0 && j->bars[p] > v) {
                j->bars[p + 1] = j->bars[p];
                p--;
            }
            j->bars[p + 1] = v;
        }
    }
    for (int b = 0; b < nb; b++)
        if (bars[b].total == 0)
            fprintf(stderr, "Предупреждение: барьер '%s' не используется ни одной джобой\n", bars[b].name);
}


#define GN (2 * MAXJ)
static unsigned char g[GN][GN];

static int acyclic(int n) {
    static int indeg[GN], q[GN];
    int h = 0, t = 0, seen = 0;
    memset(indeg, 0, sizeof indeg);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) if (g[i][j]) indeg[j]++;
    for (int i = 0; i < n; i++) if (!indeg[i]) q[t++] = i;
    while (h < t) {
        int u = q[h++]; seen++;
        for (int v = 0; v < n; v++)
            if (g[u][v] && --indeg[v] == 0) q[t++] = v;
    }
    return seen == n;
}

static int uf[MAXJ];
static int uf_find(int x) { while (uf[x] != x) x = uf[x] = uf[uf[x]]; return x; }

static void validate(void) {
    memset(g, 0, sizeof g);
    for (int j = 0; j < nj; j++)
        for (int k = 0; k < jobs[j].ndeps; k++) g[jobs[j].deps[k]][j] = 1;
    if (!acyclic(nj)) die("граф содержит цикл");

    for (int i = 0; i < nj; i++) uf[i] = i;
    for (int j = 0; j < nj; j++)
        for (int k = 0; k < jobs[j].ndeps; k++)
            uf[uf_find(j)] = uf_find(jobs[j].deps[k]);
    int root = uf_find(0);
    for (int i = 1; i < nj; i++)
        if (uf_find(i) != root)
            die("граф не связен: джобы '%s' и '%s' в разных компонентах", jobs[0].name, jobs[i].name);

    int starts = 0, ends = 0;
    for (int i = 0; i < nj; i++) {
        if (jobs[i].ndeps == 0) starts++;
        if (jobs[i].indeg_dependents == 0) ends++;
    }
    if (!starts) die("нет стартовых джоб");
    if (!ends)   die("нет завершающих джоб");

    memset(g, 0, sizeof g);
    for (int j = 0; j < nj; j++) {
        g[j][nj + j] = 1;
        for (int k = 0; k < jobs[j].ndeps; k++) g[nj + jobs[j].deps[k]][j] = 1;
        for (int m = 0; m < jobs[j].nbars; m++)
            for (int x = 0; x < nj; x++)
                for (int y = 0; y < jobs[x].nbars; y++)
                    if (jobs[x].bars[y] == jobs[j].bars[m]) g[x][nj + j] = 1;
    }
    if (!acyclic(2 * nj)) die("барьеры приводят к взаимной блокировке");

    logf_("Конфиг корректен: джоб=%d, стартовых=%d, завершающих=%d, барьеров=%d",
          nj, starts, ends, nb);
}

static void on_sigint(int s) { (void)s; got_sigint = 1; }

static int deps_done(int i) {
    for (int k = 0; k < jobs[i].ndeps; k++)
        if (jobs[jobs[i].deps[k]].state != ST_DONE) return 0;
    return 1;
}

static void *worker(void *arg) {
    int i = (int)(intptr_t)arg;
    Job *j = &jobs[i];

    pthread_mutex_lock(&mu);
    while (!aborted && !deps_done(i)) pthread_cond_wait(&cv, &mu);
    int ab = aborted;
    pthread_mutex_unlock(&mu);
    if (ab) return NULL;

    while (sem_wait(&slots) != 0 && errno == EINTR) {}

    pthread_mutex_lock(&mu);
    if (aborted) { pthread_mutex_unlock(&mu); sem_post(&slots); return NULL; }
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) {
        setpgid(0, 0);
        execl("/bin/sh", "sh", "-c", j->cmd, (char *)NULL);
        _exit(127);
    }
    if (p < 0) {
        failed = 1;
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&mu);
        logf_("ОШИБКА '%s': fork: %s", j->name, strerror(errno));
        sem_post(&slots);
        return NULL;
    }
    setpgid(p, p);
    j->pid = p;
    j->state = ST_RUN;
    pthread_mutex_unlock(&mu);
    logf_("СТАРТ  '%s' (pid %d): %s", j->name, (int)p, j->cmd);

    int status = 0;
    while (waitpid(p, &status, 0) < 0 && errno == EINTR) {}
    sem_post(&slots);

    pthread_mutex_lock(&mu);
    ab = aborted;
    pthread_mutex_unlock(&mu);
    if (ab) return NULL;

    if (!(WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
        if (WIFEXITED(status))
            logf_("ОШИБКА '%s': код возврата %d", j->name, WEXITSTATUS(status));
        else
            logf_("ОШИБКА '%s': убита сигналом %d", j->name, WTERMSIG(status));
        pthread_mutex_lock(&mu);
        j->state = ST_FAIL;
        failed = 1;
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&mu);
        return NULL;
    }

    for (int m = 0; m < j->nbars; m++) {
        Barrier *b = &bars[j->bars[m]];
        logf_("'%s' ждёт на барьере '%s' (участников: %d)", j->name, b->name, b->total);
        pthread_barrier_wait(&b->bar);
    }

    pthread_mutex_lock(&mu);
    j->state = ST_DONE;
    done_cnt++;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    logf_("ГОТОВО '%s'", j->name);
    return NULL;
}

static void abort_all(void) {
    aborted = 1;
    for (int i = 0; i < nj; i++)
        if (jobs[i].state == ST_RUN && jobs[i].pid > 0) {
            logf_("Прерываю джобу '%s' (pid %d)", jobs[i].name, (int)jobs[i].pid);
            kill(-jobs[i].pid, SIGKILL);
        }
    pthread_cond_broadcast(&cv);
}

static int run(void) {
    static pthread_t th[MAXJ];
    sem_init(&slots, 0, max_parallel);
    for (int b = 0; b < nb; b++)
        if (bars[b].total > 0) {
            int e = pthread_barrier_init(&bars[b].bar, NULL, bars[b].total);
            if (e) die("pthread_barrier_init: %s", strerror(e));
        }

    for (int i = 0; i < nj; i++) {
        int e = pthread_create(&th[i], NULL, worker, (void *)(intptr_t)i);
        if (e) {
            pthread_mutex_lock(&mu);
            abort_all();
            pthread_mutex_unlock(&mu);
            die("pthread_create: %s", strerror(e));
        }
    }

    pthread_mutex_lock(&mu);
    while (!failed && !got_sigint && done_cnt < nj) {
        pthread_cond_wait(&cv, &mu);
    }
    int rc = 0;
    if (failed || got_sigint) {
        rc = got_sigint ? 130 : 1;
        if (got_sigint) logf_("Получен сигнал, прерываю DAG");
        else logf_("Прерываю выполнение всего DAG'а");
        abort_all();
    }
    pthread_mutex_unlock(&mu);

    if (rc == 0)
        for (int i = 0; i < nj; i++) pthread_join(th[i], NULL);
    return rc;
}

int main(int argc, char **argv) {
    const char *path = NULL;
    int cli_j = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-j") && i + 1 < argc) cli_j = atoi(argv[++i]);
        else if (!path) path = argv[i];
        else { fprintf(stderr, "Использование: %s config.ini [-j N]\n", argv[0]); return 2; }
    }
    if (!path) { fprintf(stderr, "Использование: %s config.ini [-j N]\n", argv[0]); return 2; }

    t0 = time(NULL);
    parse_ini(path);
    resolve();
    if (cli_j > 0) max_parallel = cli_j;
    if (max_parallel <= 0) max_parallel = 1000000;
    validate();

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    logf_("Запуск DAG, max_parallel=%d", max_parallel);
    int rc = run();
    logf_(rc == 0 ? "DAG выполнен успешно" : "DAG завершён с ошибкой");
    fflush(stdout);
    if (rc != 0) _exit(rc);
    return 0;
}
