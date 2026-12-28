# SPDX-FileCopyrightText: 2026 Tero Korpela
# SPDX-License-Identifier: GPL-3.0-only

"""Run inside the isolated Docker build step."""
import base64
import functools
import operator
from pathlib import Path
import secrets
import socket
import struct
import subprocess
import time
import unittest

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
import paho.mqtt.client as mqtt

CONFIG = Path("/mosquitto/config")
CERT = "/mosquitto/certs/fullchain.pem"
TOPIC = "msh/EU_868/FI/2/e/Test/!DEADBEEF"
OUTSIDE_TOPIC = "msh-other/" + TOPIC.split("/", 1)[1]
PASSWORD = secrets.token_hex(16)


DEFAULT_KEY = bytes.fromhex("d4f1bb3a20290759f0bcffabcf4e6901")


def envelope(port=1, payload=b"Test", name=b"Test", key=DEFAULT_KEY, hops=7, packet_id=None):
    sender = 0xDEADBEEF
    if packet_id is None:
        packet_id = secrets.randbelow(0xFFFFFFFF) + 1
    data = bytes([0x08, port, 0x12, len(payload)]) + payload
    if key is None:
        variant = bytes([0x22, len(data)]) + data
    else:
        nonce = struct.pack("<QII", packet_id, sender, 0)
        cipher = Cipher(algorithms.AES(key), modes.CTR(nonce)).encryptor()
        encrypted = cipher.update(data) + cipher.finalize()
        channel = functools.reduce(operator.xor, name + key)
        varint = bytes([channel]) if channel < 128 else bytes([channel, 1])
        variant = b"\x18" + varint + bytes([0x2a, len(encrypted)]) + encrypted

    packet = (b"\x0d" + struct.pack("<I", sender) + b"\x15\xff\xff\xff\xff"
              + variant + b"\x35" + struct.pack("<I", packet_id) + bytes([0x48, hops, 0x78, 7]))
    return (bytes([0x0a, len(packet)]) + packet + bytes([0x12, len(name)]) + name
            + b"\x1a\x09!DEADBEEF")


def capped(original, limit):
    expected = bytearray(original)
    # The fixture ends its MeshPacket with hop_limit and hop_start.
    end = 2 + original[1]
    removed = original[end - 3] - limit
    expected[end - 3] = limit
    expected[end - 1] = original[end - 1] - removed if limit else 0
    return bytes(expected)


def configure():
    (CONFIG / "mosquitto.conf").write_text(Path(__file__).with_name("mosquitto.conf").read_text())
    (CONFIG / "passwd").unlink(missing_ok=True)
    subprocess.run(["mosquitto_passwd", "-c", str(CONFIG / "passwd"), "tester"],
                   input=f"{PASSWORD}\n{PASSWORD}\n", text=True, check=True, timeout=15)
    (CONFIG / "acl").write_text(
        f"user tester\ntopic readwrite {TOPIC}\ntopic readwrite {OUTSIDE_TOPIC}\n"
        "topic read $SYS/meshtastic/#\n")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-days", "1", "-subj", "/CN=localhost", "-addext",
                    "subjectAltName=IP:127.0.0.1", "-keyout", "/mosquitto/certs/privkey.pem",
                    "-out", CERT], check=True, stderr=subprocess.PIPE, timeout=15)


class BrokerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        configure()
        cls.start_broker()

    @classmethod
    def start_broker(cls):
        broker = subprocess.Popen(["mosquitto", "-c", str(CONFIG / "mosquitto.conf")])
        cls.addClassCleanup(broker.wait, timeout=10)
        cls.addClassCleanup(broker.terminate)
        for _ in range(100):
            if broker.poll() is not None:
                raise RuntimeError("Broker exited during startup")
            try:
                with socket.create_connection(("127.0.0.1", 1883), timeout=1):
                    return
            except ConnectionRefusedError:
                time.sleep(0.1)
        raise TimeoutError("Broker did not start")

    def exchange(self, port):
        client = mqtt.Client(transport="websockets" if port in (1884, 8884) else "tcp")
        if port in (8883, 8884):
            client.tls_set(ca_certs=CERT)
        client.username_pw_set("tester", PASSWORD)
        received = []
        subscribed = []
        connected = []
        client.on_connect = lambda c, u, flags, rc: connected.append(rc)
        client.on_subscribe = lambda c, u, mid, qos: subscribed.extend(qos)
        client.on_message = lambda c, u, msg: received.append((msg.topic, msg.payload))

        def wait_for(result, operation):
            deadline = time.monotonic() + 8
            while not result:
                self.assertLess(time.monotonic(), deadline, operation)
                self.assertEqual(client.loop(timeout=0.2), mqtt.MQTT_ERR_SUCCESS, operation)

        client.connect("127.0.0.1", port, keepalive=20)
        try:
            wait_for(connected, "CONNECT")
            self.assertEqual(connected, [0])
            client.subscribe([(TOPIC, 1), (OUTSIDE_TOPIC, 1)])
            wait_for(subscribed, "SUBSCRIBE")
            self.assertEqual(subscribed, [1, 1])
            payload = envelope()
            self.assertEqual(client.publish(TOPIC, payload, qos=1).rc, mqtt.MQTT_ERR_SUCCESS)
            wait_for(received, "PUBLISH")
            self.assertEqual(received, [(TOPIC, capped(payload, 0))])
            for original in (payload, b"\x48\x07", b""):
                received.clear()
                self.assertEqual(client.publish(OUTSIDE_TOPIC, original, qos=1).rc, mqtt.MQTT_ERR_SUCCESS)
                wait_for(received, "outside root")
                self.assertEqual(received, [(OUTSIDE_TOPIC, original)])
            print(f"PASS {port}: {TOPIC} hop_limit zeroed, {OUTSIDE_TOPIC} unchanged")
        finally:
            client.disconnect()

    def check_login(self, username, password, expected):
        client = mqtt.Client()
        if username is not None:
            client.username_pw_set(username, password)
        result = []
        client.on_connect = lambda c, u, flags, rc: result.append(rc)
        client.connect("127.0.0.1", 1883)
        try:
            for _ in range(40):
                client.loop(timeout=0.2)
                if result:
                    break
            self.assertEqual(result, [expected])
        finally:
            client.disconnect()

    def test_anonymous_rejected(self):
        self.check_login(None, None, mqtt.CONNACK_REFUSED_NOT_AUTHORIZED)

    def check_stats(self):
        client = mqtt.Client()
        client.username_pw_set("tester", PASSWORD)
        stats = {}
        def collect(client, userdata, msg):
            stats[msg.topic] = int(msg.payload)
        client.on_message = collect
        client.connect("127.0.0.1", 1883)
        try:
            # Four private-channel deliveries from exchange() precede this batch.
            second = DEFAULT_KEY[:-1] + base64.b64decode("WQ==")
            batch = [
                b"", b"invalid",
                envelope(name=b"LongFast", port=2),
                envelope(name=b"LongFast", port=3, payload=b"\xb8\x01\x11", key=second),
                envelope(name=b"LongFast", port=73, payload=b"\x60\x11", key=None),
                envelope(name=b"LongFast", key=bytes(16), packet_id=42),
                envelope(name=b"LongFast", port=1),
            ]
            for payload in batch:
                self.assertEqual(client.publish(TOPIC, payload, qos=1).rc, mqtt.MQTT_ERR_SUCCESS)
            client.subscribe("$SYS/meshtastic/#")
            expected = {
                "$SYS/meshtastic/messages/received": 4 + len(batch),
                "$SYS/meshtastic/bytes/received": 4 * len(envelope()) + sum(map(len, batch)),
                "$SYS/meshtastic/hop_limit/modified": 9,
                "$SYS/meshtastic/hop_limit/malformed": 1,
                "$SYS/meshtastic/messages/filtered": 5,
                "$SYS/meshtastic/filtered/portnum": 1,
                "$SYS/meshtastic/filtered/position_precision": 1,
                "$SYS/meshtastic/filtered/map_precision": 1,
                "$SYS/meshtastic/psk/default": 3,
                "$SYS/meshtastic/psk/unknown": 1,
            }
            deadline = time.monotonic() + 6
            while stats != expected and time.monotonic() < deadline:
                self.assertEqual(client.loop(timeout=0.2), mqtt.MQTT_ERR_SUCCESS)
            self.assertEqual(stats, expected)
            # A fresh subscription must receive every counter without new traffic.
            stats.clear()
            client.on_message = lambda c, u, msg: collect(c, u, msg) if msg.retain else None
            client.subscribe("$SYS/meshtastic/#")
            deadline = time.monotonic() + 4
            while stats != expected and time.monotonic() < deadline:
                self.assertEqual(client.loop(timeout=0.2), mqtt.MQTT_ERR_SUCCESS)
            self.assertEqual(stats, expected)
        finally:
            client.disconnect()

    def test_round_trip(self):
        for port in (1883, 1884, 8883, 8884):
            with self.subTest(port=port):
                self.exchange(port)
        self.check_stats()


class DynamicSecurityTest(BrokerTest):
    @classmethod
    def setUpClass(cls):
        configure()
        cls.admin_password = secrets.token_hex(16)
        subprocess.run(["mosquitto_ctrl", "dynsec", "init",
                        "/mosquitto/data/dynamic-security.json", "dynadmin", cls.admin_password],
                       check=True, timeout=15)
        passwd = CONFIG / "passwd"
        with passwd.open("a") as out:
            out.write(passwd.read_text().replace("tester:", "dynadmin:"))
        with (CONFIG / "mosquitto.conf").open("a") as out:
            out.write("plugin /usr/lib/mosquitto_dynamic_security.so\n"
                      "plugin_opt_config_file /mosquitto/data/dynamic-security.json\n")
        cls.start_broker()

    def test_dynamic_accounts(self):
        denied = mqtt.CONNACK_REFUSED_NOT_AUTHORIZED
        self.check_login("dynadmin", self.admin_password, 0)
        self.check_login("dynadmin", PASSWORD, denied)
        self.check_login("tester", self.admin_password, denied)
        self.check_login("unknown", PASSWORD, denied)
        # Exercise the admin's control ACL and a non-admin dynamic login.
        password = secrets.token_hex(16)
        subprocess.run(["mosquitto_ctrl", "-h", "127.0.0.1", "-u", "dynadmin",
                        "-P", self.admin_password, "dynsec", "createClient", "extra",
                        "-p", password], check=True, timeout=15)
        self.check_login("extra", password, 0)


class FilterOptionsTest(unittest.TestCase):
    def check_options(self, options, cases, expect_warning=False, topic=TOPIC, counters=None):
        conf = CONFIG / "hops-test.conf"
        conf.write_text(
            "listener 1885 127.0.0.1\nallow_anonymous true\n"
            "plugin /usr/local/lib/libmosquitto_msh_plugin.so\n"
            + "".join(f"plugin_opt_{line}\n" if line.startswith("msh_") else f"plugin_opt_meshtastic_{line}\n"
                      for line in options))
        broker = subprocess.Popen(["mosquitto", "-c", str(conf)], stderr=subprocess.PIPE, text=True)
        try:
            if cases is None:
                self.assertNotEqual(broker.wait(timeout=5), 0)
                return
            client = mqtt.Client()
            received = []
            client.on_message = lambda c, u, msg: received.append((msg.topic, msg.payload))
            for _ in range(50):
                self.assertIsNone(broker.poll())
                try:
                    client.connect("127.0.0.1", 1885)
                    break
                except ConnectionRefusedError:
                    time.sleep(0.1)
            else:
                self.fail("Hop test broker did not start")
            try:
                client.subscribe([(topic, 0), (OUTSIDE_TOPIC, 0)])
                expected = []
                for payload, limit in cases:
                    client.publish(topic, payload)
                    if limit is not None:
                        expected.append((topic, capped(payload, limit)))
                # Same ordered connection, so the outside marker follows every delivery.
                marker = (OUTSIDE_TOPIC, b"done")
                client.publish(*marker)
                expected.append(marker)
                deadline = time.monotonic() + 5
                while marker not in received and time.monotonic() < deadline:
                    self.assertEqual(client.loop(timeout=0.2), mqtt.MQTT_ERR_SUCCESS)
                self.assertEqual(received, expected)
                if counters:
                    stats = {}
                    client.on_message = lambda c, u, msg: stats.update({msg.topic: int(msg.payload)})
                    client.subscribe([(name, 0) for name in counters])
                    deadline = time.monotonic() + 5
                    while stats != counters and time.monotonic() < deadline:
                        self.assertEqual(client.loop(timeout=0.2), mqtt.MQTT_ERR_SUCCESS)
                    self.assertEqual(stats, counters)
            finally:
                client.disconnect()
        finally:
            broker.terminate()
            _, logs = broker.communicate(timeout=5)
        warning = "Private channel messages that cannot be decrypted"
        self.assertEqual(logs.count(warning), int(expect_warning), logs)

    def test_map_precision(self):
        topic = "msh/EU_868/FI/2/map/"

        def report(bits, name=b"Private", key=None):
            # MapReport.position_precision is field 12, unlike Position.precision_bits.
            return envelope(port=73, payload=bytes([0x60, bits]), name=name, key=key)

        self.check_options([], [
            (report(9), None), (report(10), 7), (report(16), 7), (report(17), None),
            (report(32, b"LongFast"), None), (report(17, key=DEFAULT_KEY), None),
            (envelope(port=73, payload=b"\xff", key=None), None),
            (envelope(port=73, payload=b"", key=None), None),
        ], topic=topic)
        self.check_options(["meshmapfilter_precision_min 11", "meshmapfilter_precision_max 12",
                            "positionfilter_enabled false"], [
            (report(10), None), (report(11), 7), (report(12), 7), (report(13), None),
        ], topic=topic + "!DEADBEEF")
        self.check_options(["meshmapfilter_enabled false"], [
            (report(32), 7), (report(32, b"LongFast"), 7),
            (envelope(port=3, payload=b"\xb8\x01\x20", name=b"LongFast", key=None), None),
        ], topic=topic)
        self.check_options(["positionfilter_precision_max 12"], [(report(16), 7)], topic=topic)
        self.check_options([], [(report(32), 7)], topic="other/2/map/")
        self.check_options([], [(report(32), 7)], topic="msh/2/mapping/")

    def test_wrong_psk_strict(self):
        wrong_key = envelope(name=b"LongFast", key=bytes(16), packet_id=42)
        self.check_options(["public_channels LongFast", "public_drop_invalid true", "msh_stats_interval 1"],
                           [(wrong_key, None)], counters={
                               "$SYS/meshtastic/psk/unknown": 1,
                               "$SYS/meshtastic/psk/default": 0,
                               "$SYS/meshtastic/messages/filtered": 1,
                           })

    def test_public_channel_warning(self):
        private = envelope(name=b"Private", key=bytes(16), packet_id=42)
        invalid = envelope(name=b"LongFast", key=bytes(16), packet_id=42)
        strict = "public_drop_invalid true"
        self.check_options([strict, "public_channels *"], [(private, None)], expect_warning=True)
        self.check_options(["public_channels LongFast, *", strict], [(private, None)], expect_warning=True)
        self.check_options(["public_channels *", "public_drop_invalid false"], [(private, 7)])
        self.check_options(["public_channels LongFast", strict], [(private, 7), (invalid, None)])

    def test_hop_options(self):
        for options, expected in [
            ([], 6),
            (["hops_enabled true", "hops_maxhops 2"], 2),
            (["hops_enabled false", "hops_maxhops 2"], 6),
            (["hops_maxhops 2"], 6),
            (["hops_enabled invalid"], None),
            (["hops_maxhops -1"], None),
            (["hops_maxhops 8"], None),
            (["public_psks invalid"], None),
            (["portfilter_ports 1,512"], None),
            (["positionfilter_precision_min 17"], None),
            (["meshmapfilter_precision_min 17"], None),
            (["meshmapfilter_precision_max 33"], None),
            (["meshmapfilter_enabled invalid"], None),
            (["public_drop_invalid maybe"], None),
        ]:
            with self.subTest(options=options):
                cases = None if expected is None else [(envelope(hops=6), expected)]
                self.check_options(options, cases)


    def test_public_filters(self):
        second = DEFAULT_KEY[:-1] + base64.b64decode("WQ==")

        def public(**kwargs):
            return envelope(name=b"LongFast", **kwargs)

        cases = [
            (b"", None), (b"\x48\x06", None), (b"\x0a\x05", None),
            (b"\x12\x04Test", None), (envelope(name=b""), None),
            (envelope(name=b"Private", port=2), 2),
            (public(port=2), None), (public(port=1), 2),
            (public(port=2, key=second), None), (public(port=1, key=second), 2),
            (public(port=2, key=None), None), (public(key=None), 2),
            (public(port=3, payload=b"\xff"), None),
            (public(port=3, payload=b""), None),
            (public(key=bytes(16), packet_id=42), 2),
        ]
        for bits in (9, 10, 16, 17, 32):
            cases.append((public(port=3, payload=bytes([0xb8, 1, bits])),
                          2 if 10 <= bits <= 16 else None))
        self.check_options([], [(public(port=2), 7)])
        self.check_options(["hops_enabled true", "hops_maxhops 2", "portfilter_enabled true"], cases)
        self.check_options(["root_topic region/msh/#"], [(public(port=2), 7)])
        self.check_options(["hops_enabled false", "msh_stats_interval 0", "public_channels Other, Test",
                            "public_drop_invalid true", "portfilter_enabled true", "portfilter_ports 2, 3"], [
            (envelope(port=1), None), (envelope(port=2), 7),
            (envelope(key=bytes(16), packet_id=42), None),
            (public(port=1), 7), (b"", None),
        ])
        for key in (bytes(range(16)), bytes(range(32))):
            self.check_options(["public_channels *", "public_drop_invalid true",
                                "portfilter_enabled true", "public_psks " + base64.b64encode(key).decode()], [
                (envelope(key=key), 7), (envelope(key=key, port=2), None),
            ], expect_warning=True)
        self.check_options(["public_channels *", "portfilter_enabled false",
                            "positionfilter_enabled true"], [
            (envelope(port=2), 7), (envelope(port=3, payload=b"\xff"), None),
        ])
        self.check_options(["public_channels *", "portfilter_enabled false",
                            "positionfilter_enabled false"], [
            (envelope(port=2), 7), (envelope(port=3, payload=b"\xff"), 7),
        ])
        self.check_options(["public_channels *", "positionfilter_precision_min 5",
                            "positionfilter_precision_max 6"], [
            (envelope(port=3, payload=b"\xb8\x01\x05", key=None), 7),
            (envelope(port=3, payload=b"\xb8\x01\x0a"), None),
        ])


if __name__ == "__main__":
    unittest.main(verbosity=2)
