#include "contracts.h"

int gcd(int a, int b) {
    if (a == 0) return b;
    if (b == 0) return a;

    int min = (a < b) ? a : b;

    for (int i = min; i >= 1; i--) {
        if (a % i == 0 && b % i == 0) {
            return i;
        }
    }
    return 1;
}

float my_exp(int x) {
    if (x < 0) {
        return 0.0f;
    }

    double sum = 1.0;
    double factorial = 1.0;

    for (int n = 1; n <= x; n++) {
        factorial *= n;
        sum += 1.0 / factorial;
    }

    return (float)sum;
}
