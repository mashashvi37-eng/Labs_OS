#include "contracts.h"

int gcd(int a, int b) {
    while (b != 0) {
        int temp = b;
        b = a % b;
        a = temp;
    }

    return a;
}

float my_exp(int x) {
    if (x <= 0) {
        return 0.0f;
    }

    float base = 1.0f + 1.0f / (float)x;
    float result = 1.0f;

    for (int i = 0; i < x; i++) {
        result *= base;
    }

    return result;
}   
