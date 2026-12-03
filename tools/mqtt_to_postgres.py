#!/usr/bin/env python3
"""
MQTT-to-PostgreSQL bridge for ESP32-S3 Predictive Maintenance telemetry.
Stores device anomaly scores and vibration/acoustic metrics into PostgreSQL.

Requires: pip install paho-mqtt psycopg2-binary
Usage:
  set DATABASE_URL=postgresql://user:pass@host:5432/deviceshield_iq?sslmode=require
  python tools/mqtt_to_postgres.py --broker broker.hivemq.com
"""
import argparse
import json
import os
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--broker", default="broker.hivemq.com", help="MQTT broker host")
    ap.add_argument("--port", type=int, default=1883, help="MQTT broker port")
    ap.add_argument("--topic", default="deviceshield/+/telemetry", help="MQTT topic")
    ap.add_argument("--db-url", default=os.environ.get("DATABASE_URL"), help="PostgreSQL URL")
    args = ap.parse_args()

    if not args.db_url:
        print("Error: set DATABASE_URL env var or pass --db-url", file=sys.stderr)
        sys.exit(1)

    import paho.mqtt.client as mqtt
    import psycopg2

    conn = psycopg2.connect(args.db_url)
    conn.autocommit = True
    cur = conn.cursor()
    cur.execute("""
        CREATE TABLE IF NOT EXISTS vibration_telemetry (
            id BIGSERIAL PRIMARY KEY,
            created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
            device_id TEXT NOT NULL,
            mse REAL NOT NULL,
            status TEXT NOT NULL,
            rms REAL NOT NULL,
            peak REAL NOT NULL,
            dom_hz REAL NOT NULL,
            aud_rms REAL NOT NULL
        );
    """)
    print("[bridge] PostgreSQL table ready.")

    def on_connect(client, userdata, flags, rc, properties=None):
        print(f"[bridge] MQTT connected rc={rc}, subscribing to {args.topic}")
        client.subscribe(args.topic)

    def on_message(client, userdata, msg):
        try:
            d = json.loads(msg.payload.decode("utf-8"))
            cur.execute(
                """INSERT INTO vibration_telemetry
                   (device_id, mse, status, rms, peak, dom_hz, aud_rms)
                   VALUES (%s, %s, %s, %s, %s, %s, %s)""",
                (d["device"], float(d["mse"]), d["status"],
                 float(d["rms"]), float(d["peak"]), float(d["dom_hz"]), float(d["aud_rms"]))
            )
            print(f"[db] {d['device']} mse={d['mse']:.5f} status={d['status']}")
        except Exception as e:
            print(f"[bridge] Error handling message: {e}", file=sys.stderr)

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    client.on_connect = on_connect
    client.on_message = on_message
    client.connect(args.broker, args.port, 60)
    client.loop_forever()


if __name__ == "__main__":
    main()
