#include <stdio.h>

#include "contracts.h"

static void clear_input(void) {
    int c;
    while ((c = getchar()) != '\n' && c != EOF);
}

int main(void) {
    int command;

    printf("1 a b - gcd: Euclid alg\n");
    printf("2 x   - exp: (1+1/x)^x\n");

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

        if (command == 1) {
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

            printf("GCD = %d\n", gcd(a, b));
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

            printf("e = %.6f\n", my_exp(x));
        }
        else {
            printf("Unknown command\n");
            clear_input();
        }
    }
    printf("\n");
    return 0;
}
