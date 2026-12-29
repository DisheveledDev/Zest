"""Ports for the servers a test starts. Each test has a range of its own, below the ones systems hand out, so tests can run side by side."""
import random, socket

def picker(low, high):
    left = random.sample(range(low, high), high - low)
    def free():
        while left:
            port = left.pop()
            with socket.socket() as s:
                try: s.bind(("127.0.0.1", port)); return port
                except OSError: pass
        raise RuntimeError(f"no free port from {low} to {high}")
    return free
