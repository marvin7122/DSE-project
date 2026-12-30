"""E116: run a DuckDB shell on one query and time single executions with microsecond marks."""
import contextlib, fcntl, os, subprocess, time

ROOT = os.path.expanduser('~/autoresearch/duckdb')
DATABASE = os.path.expanduser('~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb')
LOCK = os.path.expanduser('~/autoresearch/dse-build/build.lock')
MARK = "SELECT 'MARK', epoch_us(now());"


def busy_share(seconds=3.0):
    def read():
        fields = [int(x) for x in open('/proc/stat').readline().split()[1:9]]
        return sum(fields), fields[3] + fields[4]
    total0, idle0 = read()
    time.sleep(seconds)
    total1, idle1 = read()
    return 1 - (idle1 - idle0) / (total1 - total0)


@contextlib.contextmanager
def idle_machine():
    """Hold the build lock while the machine is idle; never wait for idleness with the lock held."""
    with open(LOCK, 'a') as handle:
        while True:
            fcntl.flock(handle, fcntl.LOCK_EX)
            if busy_share() < 0.03:
                break
            fcntl.flock(handle, fcntl.LOCK_UN)
            time.sleep(15)
        try:
            yield
        finally:
            fcntl.flock(handle, fcntl.LOCK_UN)
            time.sleep(5)


def query_text(name):
    return subprocess.run([f'{ROOT}/bin/packed6', '-noheader', '-list', DATABASE, '-readonly', '-c',
                           f'SELECT query FROM tpch_queries() WHERE query_nr = {int(name[4:])}'],
                          check=True, capture_output=True, text=True).stdout.strip().rstrip(';')


def shell(binary, script, prefix=()):
    done = subprocess.run([*prefix, f'{ROOT}/bin/{binary}', '-readonly', DATABASE], input=script,
                          capture_output=True, text=True)
    if done.returncode != 0 or 'Error' in done.stderr:
        raise RuntimeError(f'{binary}: {done.stderr[:500]}')
    return done.stdout


def timed_start(binary, query, threads, samples, block=1, settings=(), prefix=()):
    """One process: a cold execution, then `samples` samples of `block` executions. Microseconds per execution."""
    lines = ['.mode csv', '.headers off', f'SET threads = {threads};', 'SET unchained_join = true;',
             'SET unchained_aggregate = true;', *settings, MARK, query + ';', MARK]
    for _ in range(samples):
        lines += [query + ';'] * block + [MARK]
    marks = [int(line.split(',')[1]) for line in shell(binary, '\n'.join(lines) + '\n', prefix).splitlines()
             if line.startswith(('MARK,', '"MARK",'))]
    assert len(marks) == samples + 2, f'{binary}: {len(marks)} marks'
    return marks[1] - marks[0], [(b - a) / block for a, b in zip(marks[1:], marks[2:])]
