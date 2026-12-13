int count(int n) {
    int s = 0, i = 1;
    while (i <= n) { s = s + i; i = i + 1; }
    return s;
}
long big(long a) { return a * 3 - 1; }
int main(void) { return count(10); }
