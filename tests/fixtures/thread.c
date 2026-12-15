/* Index only. Main and a worker both write Shared without a lock. */
struct Shared { int value; };
static struct Shared state;
void thrd_create(void (*entry)(void));
static void unused(void) {}
static void worker(void) { state.value = 1; }
int main(void) {
    thrd_create(&worker);
    state.value = 2;
    return 0;
}
