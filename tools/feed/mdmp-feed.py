#!/usr/bin/env python3
"""The update feed over HTTPS (docs/releasing.md): the files of one folder, read only, nothing else.

    mdmp-feed.py --dir /opt/mdmp-update --cert fullchain.pem --key key.pem [--port 443] [--bind 0.0.0.0]

Releases are signed, so HTTPS here is for privacy and for networks that let only it through. A renewed certificate is
taken at the next connection, without a restart. No listing of folders, no addresses in the log.
"""
import argparse
import http.server
import os
import ssl
import sys
import threading

MAX_CONNECTIONS = 64  # at once; more are closed at once
IDLE_SECONDS = 30  # a connection that sends or takes nothing this long is closed


class Certificate:
    """The TLS settings, made anew when the certificate's files change."""

    def __init__(self, cert, key):
        self.cert, self.key = cert, key
        self.lock = threading.Lock()
        self.stamp = None
        self.context = None

    def current(self):
        stamp = (os.stat(self.cert).st_mtime_ns, os.stat(self.key).st_mtime_ns)
        with self.lock:
            if stamp != self.stamp:
                context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
                context.minimum_version = ssl.TLSVersion.TLSv1_2
                context.load_cert_chain(self.cert, self.key)
                context.set_alpn_protocols(["http/1.1"])
                self.context, self.stamp = context, stamp
                print("certificate loaded", flush=True)
            return self.context


class Handler(http.server.SimpleHTTPRequestHandler):
    server_version = "mdmp-feed"
    sys_version = ""
    protocol_version = "HTTP/1.1"
    timeout = IDLE_SECONDS

    def list_directory(self, path):  # never a listing of a folder
        self.send_error(404)
        return None

    def end_headers(self):
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()

    def do_POST(self):
        self.send_error(405)

    def log_message(self, format, *args):  # nothing about who asks
        pass

    def log_error(self, format, *args):
        pass


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 64

    def __init__(self, address, directory, certificate):
        self.certificate = certificate
        self.slots = threading.BoundedSemaphore(MAX_CONNECTIONS)
        super().__init__(address, lambda *a, **k: Handler(*a, directory=directory, **k))

    def get_request(self):
        connection, address = self.socket.accept()
        connection.settimeout(IDLE_SECONDS)
        try:
            # the handshake happens on the connection's own thread
            return self.certificate.current().wrap_socket(connection, server_side=True,
                                                          do_handshake_on_connect=False), address
        except OSError:
            connection.close()
            raise

    def verify_request(self, request, client_address):
        if self.slots.acquire(blocking=False):
            return True
        return False

    def process_request_thread(self, request, client_address):
        try:
            request.do_handshake()
            super().process_request_thread(request, client_address)
        except (ssl.SSLError, OSError):
            self.shutdown_request(request)
        finally:
            self.slots.release()

    def handle_error(self, request, client_address):
        pass  # a client that went away, or spoke something else


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dir", required=True)
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--port", type=int, default=443)
    parser.add_argument("--bind", default="0.0.0.0")
    options = parser.parse_args()
    certificate = Certificate(options.cert, options.key)
    try:
        certificate.current()
    except (OSError, ssl.SSLError) as error:
        sys.exit(f"cannot load the certificate: {error}")
    server = Server((options.bind, options.port), os.path.abspath(options.dir), certificate)
    print(f"the update feed on HTTPS {options.bind}:{options.port}, files of {options.dir}", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
