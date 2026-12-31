import { useEffect, useRef, useState } from "react";
import { connect } from "mqtt";
import MotorControl from "./MotorControl";
import "./App.css";

const sensors = [
  { key: "voltage_V", name: "Voltage", unit: "V", icon: "⚡" },
  { key: "current_A", name: "Current", unit: "A", icon: "🔌" },
  { key: "power_W", name: "Power", unit: "W", icon: "📊" },
  { key: "temperature_C", name: "Temperature", unit: "°C", icon: "🌡️" },
  { key: "vibration_rms_mV", name: "Vibration", unit: "mV", icon: "〰️" },
];

// Clamp display values only. Keep raw telemetry for alerts and motor control.
function displayReading(value) {
  return Number.isFinite(value) ? Math.max(0, value) : NaN;
}

function SensorChart({ history, sensorKey, limit }) {
  const points = history.map((item, i) => ({
    x: 12 + (i / Math.max(history.length - 1, 1)) * 576,
    value: displayReading(item[sensorKey]),
  })).filter(p => Number.isFinite(p.value));

  if (!points.length) {
    return <p className="empty">Waiting for sensor readings...</p>;
  }

  const values = points.map(p => p.value);
  if (Number.isFinite(limit)) values.push(limit);

  const min = Math.min(...values);
  const max = Math.max(...values);
  const padding = (max - min) * 0.1 || 1;
  const low = min - padding;
  const high = max + padding;

  const y = value => 160 - ((value - low) / (high - low)) * 145;

  const line = points
    .map(p => `${p.x},${y(p.value)}`)
    .join(" ");

  return (
    <div className="chart">
      <div className="chart-range">
        <span>Max {max.toFixed(2)}</span>
        <span>Min {min.toFixed(2)}</span>
      </div>

      <svg viewBox="0 0 600 175" role="img" aria-label="Sensor reading history">
        {[20, 55, 90, 125, 160].map(pos => (
          <line key={pos} x1="12" x2="588" y1={pos} y2={pos}
            stroke="#334155" strokeDasharray="4 5" />
        ))}

        {Number.isFinite(limit) && (
          <line x1="12" x2="588" y1={y(limit)} y2={y(limit)}
            stroke="#fb7185" strokeWidth="2" strokeDasharray="7 5" />
        )}

        <polyline points={line} fill="none" stroke="#38bdf8"
          strokeWidth="3" strokeLinejoin="round" />

        {points.map((p, i) => (
          <circle key={i} cx={p.x} cy={y(p.value)} r="3" fill="#38bdf8">
            <title>{p.value.toFixed(2)}</title>
          </circle>
        ))}
      </svg>
    </div>
  );
}

export default function App() {
  const [status, setStatus] = useState("Connecting");
  const [data, setData] = useState({});
  const [history, setHistory] = useState([]);
  const [selected, setSelected] = useState("temperature_C");
  const [limits, setLimits] = useState({});
  const [paused, setPaused] = useState(false);
  const [updated, setUpdated] = useState("");

  const mqttRef = useRef(null);
  const pausedRef = useRef(false);
  const latest = useRef({ data: {}, history: [], updated: "" });

  useEffect(() => {
    const url = import.meta.env.VITE_MQTT_URL;
    const topic = import.meta.env.VITE_MQTT_TOPIC;

    if (!url || !topic) {
      setStatus("Missing MQTT settings");
      return;
    }

    const client = connect(url);
    mqttRef.current = client;

    client.on("connect", () => {
      setStatus("Connected");
      client.subscribe(topic, error => {
        if (error) setStatus("Subscription failed");
      });
    });

    client.on("reconnect", () => setStatus("Reconnecting"));
    client.on("close", () => setStatus("Disconnected"));
    client.on("error", () => setStatus("Connection error"));

    client.on("message", (_, message) => {
      try {
        const payload = JSON.parse(message.toString());

        if (!payload || typeof payload !== "object" ||
            Array.isArray(payload)) return;

        const next = {
          data: payload,
          history: [...latest.current.history, payload].slice(-60),
          updated: new Date().toLocaleTimeString(),
        };

        latest.current = next;

        if (!pausedRef.current) {
          setData(next.data);
          setHistory(next.history);
          setUpdated(next.updated);
        }
      } catch {
        console.warn("Invalid telemetry JSON");
      }
    });

    return () => {
      mqttRef.current = null;
      client.end(true);
    };
  }, []);

  function togglePause() {
    const next = !pausedRef.current;
    pausedRef.current = next;
    setPaused(next);

    if (!next) {
      setData(latest.current.data);
      setHistory(latest.current.history);
      setUpdated(latest.current.updated);
    }
  }

  function getBand(key) {
    const parse = value => value == null || value === "" ? NaN : Number(value);
    return {
      warning: parse(limits[key]?.warning),
      red: parse(limits[key]?.red),
    };
  }

  function getHealth(key) {
    const { warning, red } = getBand(key);
    if (!Number.isFinite(data[key]) || !Number.isFinite(warning) ||
        !Number.isFinite(red) || warning >= red) return "unknown";
    if (data[key] >= red) return "red";
    if (data[key] >= warning) return "yellow";
    return "green";
  }

  function setThreshold(key, type, value) {
    setLimits(prev => ({
      ...prev,
      [key]: { ...prev[key], [type]: value },
    }));
  }

  const activeSensor = sensors.find(s => s.key === selected) ?? sensors[0];
  const alarms = sensors.filter(s => getHealth(s.key) === "red");
  const activeBand = getBand(activeSensor.key);
  const invalidBand = Number.isFinite(activeBand.warning) &&
    Number.isFinite(activeBand.red) && activeBand.warning >= activeBand.red;

  return (
    <main className="dashboard">
      <header className="header">
        <div>
          <div className="eyebrow">INDUSTRIAL MONITORING</div>
          <h1>Machine Dashboard</h1>
          <p>Machine ID · {data.machine_id || "machine_01"}</p>
        </div>

        <div className="controls">
          <span className={`badge ${status === "Connected" ? "online" : ""}`}>
            ● MQTT {status}
          </span>
          <button onClick={togglePause}>
            {paused ? "▶ Resume" : "Ⅱ Pause"}
          </button>
        </div>
      </header>

      <div className="summary">
        <span>Last update · {updated || "Waiting for data"}</span>
        <span>{paused ? "Display paused" : "Live monitoring"}</span>
        <span className={data.motor_command_on ? "motor-on" : ""}>
          Motor command · {
            data.motor_command_on == null
              ? "Unknown"
              : data.motor_command_on ? "ON" : "OFF"
          }
        </span>
      </div>

      {alarms.length > 0 && (
        <div className="alarm-banner" role="alert">
          ⚠ Threshold exceeded: {alarms.map(s => s.name).join(", ")}
        </div>
      )}

      <MotorControl key={status === "Connected" ? "online" : "offline"}
        clientRef={mqttRef} connected={status === "Connected"}
        actualPwm={data.motor_pwm} />

      <h2>Sensor readings</h2>

      <div className="grid">
        {sensors.map(sensor => {
          const value = displayReading(data[sensor.key]);
          const health = getHealth(sensor.key);
          const labels = {
            green: "Normal", yellow: "Warning", red: "Critical",
            unknown: !Number.isFinite(value) ? "No data" : "Set valid thresholds",
          };

          return (
            <button
              key={sensor.key}
              className={`card ${health} ${selected === sensor.key ? "selected" : ""}`}
              onClick={() => setSelected(sensor.key)}
              aria-pressed={selected === sensor.key}
            >
              <div className="card-title">{sensor.icon} {sensor.name}</div>
              <div className="reading">
                {Number.isFinite(value) ? value.toFixed(2) : "--"}
                <small> {sensor.unit}</small>
              </div>
              <span className={`status-indicator ${health}`} aria-hidden="true" />
              <div className={`card-status status-${health}`}>{labels[health]}</div>
            </button>
          );
        })}
      </div>

      <section className="panel">
        <div className="panel-header">
          <div>
            <h2>{activeSensor.name} history</h2>
            <p>Last 60 MQTT messages</p>
          </div>

          <select value={activeSensor.key} onChange={e => setSelected(e.target.value)}>
            {sensors.map(s => (
              <option key={s.key} value={s.key}>{s.name}</option>
            ))}
          </select>
        </div>

        <SensorChart
          history={history}
          sensorKey={activeSensor.key}
          limit={invalidBand ? NaN : activeBand.red}
        />

        <div className="threshold">
          <label>
            Warning threshold ({activeSensor.unit || "PWM"})
            <input type="number" step="any" placeholder="Warning"
              value={limits[activeSensor.key]?.warning ?? ""}
              onChange={e => setThreshold(activeSensor.key, "warning", e.target.value)} />
          </label>
          <label>
            Critical threshold ({activeSensor.unit || "PWM"})
            <input type="number" step="any" placeholder="Critical"
              value={limits[activeSensor.key]?.red ?? ""}
              onChange={e => setThreshold(activeSensor.key, "red", e.target.value)} />
          </label>
          <button onClick={() => setLimits(prev => ({ ...prev, [activeSensor.key]: {} }))}>
            Clear
          </button>
        </div>
        {invalidBand ? (
          <p className="status-red" role="status">Critical must be greater than warning.</p>
        ) : (
          <p>Set both thresholds to enable the lights. Green is below warning, yellow starts at warning, and red starts at critical.</p>
        )}
      </section>
    </main>
  );
}