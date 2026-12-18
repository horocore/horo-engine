"""Verify native stop requests drain the product once, without reporting frame completion."""

import select
import signal
import subprocess
import sys


def check_shutdown(engine: str, mode: str, *options: str) -> None:
    command = [engine, "--run-network-product", mode, "10000", *options]
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True) as product:
        try:
            if not select.select([product.stdout], [], [], 10)[0]:
                raise TimeoutError("Network product did not report startup")
            if product.stdout.readline().strip() != "network product started":
                raise RuntimeError("Unexpected network product startup")
            product.send_signal(signal.SIGTERM)
            product.send_signal(signal.SIGINT)
            output, _ = product.communicate(timeout=10)
        finally:
            if product.poll() is None:
                product.kill()
        if product.returncode or output.splitlines() != [f"network product stopped in mode {mode}"]:
            raise RuntimeError(f"Unexpected shutdown ({product.returncode}): {output}")


if __name__ == "__main__":
    check_shutdown(*sys.argv[1:])
