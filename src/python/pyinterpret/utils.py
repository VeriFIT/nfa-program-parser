import sys
import time


def timed(*iarg, **ikwargs):
    """Decorator function for timing

    :param func: wrapped function
    :param kwargs: additional arguments
    :return:
    """
    def wrapper(func):
        def inner_wrapper(*args, **kwargs):
            tic = time.perf_counter()
            result = func(*args, **kwargs)
            toc = time.perf_counter()
            # Same precision as bench.hh; four decimals hid everything under 0.1 ms.
            print(f"{ikwargs.get('timer', 'unknown')}: {toc - tic:.9g}")
            return result
        return inner_wrapper
    return wrapper


def die(msg):
    print(msg, file=sys.stderr)
    sys.exit(1)


def print_seconds(name, seconds):
    print(f"{name}: {seconds:.9g}", flush=True)


def report(name, value):
    """Prints '<name>: <value>', booleans as 'true'/'false', as bench::report() does."""
    if isinstance(value, bool):
        value = 'true' if value else 'false'
    print(f"{name}: {value}", flush=True)


def measure(name, func):
    """Runs func once, prints its time as name and returns its result, as bench::measure() does."""
    tic = time.perf_counter()
    result = func()
    print_seconds(name, time.perf_counter() - tic)
    return result


def measure_auto(name, func, step_of_operation=True):
    """Times func as name and, if step_of_operation, as 'operation', as bench::measure_auto() does: a call of
    10 ms or more is timed once, a shorter one as the median over 5 batches of at least 10 ms of the time per
    call. func must not modify its inputs. Returns the result of the first call."""
    min_batch, batches, max_calls = 0.01, 5, 1 << 24
    tic = time.perf_counter()
    result = func()
    elapsed = time.perf_counter() - tic
    if elapsed < min_batch:
        def batch(calls):
            batch_start = time.perf_counter()
            for _ in range(calls):
                func()
            return time.perf_counter() - batch_start

        calls = 1
        while calls < max_calls and batch(calls) < min_batch:
            calls *= 2
        per_call = sorted(batch(calls) / calls for _ in range(batches))
        elapsed = per_call[batches // 2]
    print_seconds(name, elapsed)
    if step_of_operation:
        print_seconds("operation", elapsed)
    return result
