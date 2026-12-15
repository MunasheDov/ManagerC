struct State { int count, limit; };
int clamp(int value);

int update(struct State *s, int value) {
    s->count = clamp(value);
    return s->count;
}
