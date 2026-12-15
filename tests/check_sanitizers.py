"""An uninstrumented stress binary must not pass the gate."""
import subprocess
import sys

for option, diagnostic in [('--asan', 'AddressSanitizer: heap-buffer-overflow'),
                           ('--ubsan', 'runtime error: signed integer overflow')]:
    result = subprocess.run([sys.argv[1], option], text=True, capture_output=True, timeout=10)
    if not result.returncode or diagnostic not in result.stderr:
        raise SystemExit(f'{option}: expected fatal {diagnostic}, got {result}')
    print(f'negative control: exit {result.returncode}, {diagnostic}')
