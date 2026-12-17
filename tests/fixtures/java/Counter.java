package demo;

public final class Counter {
    public enum Mode { ADD, RESET }
    public record Step(int delta) {}

    private static final String BANNER = """
        {"mode": "counter"}""";

    private int total;
    private Mode mode = Mode.ADD;

    public Counter(int start) {
        this.total = start;
    }

    public static void main(String[] args) {
        Counter c = new Counter(1);
        c.apply(new Step(2));
        Runnable cb = c::reset;
        cb.run();
    }

    public void apply(Step s) {
        bump(s.delta());
        bump(s.delta(), 1);
    }

    private void bump(int n) {
        total += n;
    }

    private void bump(int n, int scale) {
        total += n * scale;
    }

    private void reset() {
        mode = Mode.RESET;
        total = 0;
    }
}
