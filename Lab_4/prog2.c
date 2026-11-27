#include <stdio.h>
#include <dlfcn.h>

#include "contracts.h"

#define LIB1 "./librealization1.so"
#define LIB2 "./librealization2.so"

static void clear_input(void) {
    int c;
    while ((c = getchar()) != '\n' && c != EOF);
}

int main(void) {
    void *library = NULL;

    gcd_func *gcd_realization = NULL;
    e_func   *e_realization   = NULL;

    int current_realization = 1;

    library = dlopen(LIB1, RTLD_NOW | RTLD_LOCAL);

    if (library == NULL) {
        printf("Library loading error: %s\n", dlerror());
        return 1;
    }

    gcd_realization = (gcd_func *)dlsym(library, "gcd");
    e_realization   = (e_func *)dlsym(library, "my_exp");

    if (gcd_realization == NULL || e_realization == NULL) {
        printf("Function loading error: %s\n", dlerror());
        dlclose(library);
        return 1;
    }

    printf("0 - switch implementation\n");
    printf("1 a b - gcd: Naive alg\n");
    printf("2 x - exp: Taylor row\n");

    int command;

    while (1) {
        printf("> ");

        if (scanf("%d", &command) != 1) {
            if (feof(stdin)) {
                break;
            }

            clear_input();
            printf("Invalid command\n");
            continue;
        }

        if (command == 0) {
            const char *path = (current_realization == 1) ? LIB2 : LIB1;

            void *new_library = dlopen(path, RTLD_NOW | RTLD_LOCAL);

            if (new_library == NULL) {
                printf("Library loading error: %s\n", dlerror());
                continue;
            }

            gcd_func *new_gcd = (gcd_func *)dlsym(new_library, "gcd");
            e_func   *new_e   = (e_func *)dlsym(new_library, "e");

            if (new_gcd == NULL || new_e == NULL) {
                printf("Function loading error: %s\n", dlerror());
                dlclose(new_library);
                continue;
            }

            dlclose(library);

            library = new_library;
            gcd_realization = new_gcd;
            e_realization = new_e;
            current_realization = (current_realization == 1) ? 2 : 1;

            printf("Switched to realization %d\n", current_realization);
        }
        else if (command == 1) {
            int a, b;

            if (scanf("%d %d", &a, &b) != 2) {
                if (feof(stdin)) {
                    break;
                }

                clear_input();
                printf("Invalid arguments\n");
                continue;
            }

            if (a <= 0 || b <= 0) {
                printf("Numbers must be positive\n");
                continue;
            }

            printf("GCD = %d\n", gcd_realization(a, b));
        }
        else if (command == 2) {
            int x;

            if (scanf("%d", &x) != 1) {
                if (feof(stdin)) {
                    break;
                }

                clear_input();
                printf("Invalid argument\n");
                continue;
            }

            if (x <= 0) {
                printf("x must be positive\n");
                continue;
            }

            printf("e = %.6f\n", e_realization(x));
        }
        else {
            printf("Unknown command\n");
            clear_input();
        }
    }
    printf("\n");
    dlclose(library);

    return 0;
} 
