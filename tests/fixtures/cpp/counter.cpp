struct Counter {
    int value;
    int get() const { return value; }
};

static int initial() { return 0; }

void reset(Counter &counter) {
    counter.value = initial();
}
