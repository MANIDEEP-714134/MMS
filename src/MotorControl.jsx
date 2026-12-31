import { useCallback, useEffect, useRef, useState } from "react";

const COMMAND_TOPIC = import.meta.env.VITE_MOTOR_COMMAND_TOPIC ||
  "machine_monitor/machine_01/motor/command";

export default function MotorControl({ clientRef, connected, actualPwm }) {
  const [speed, setSpeed] = useState(150);
  const [running, setRunning] = useState(false);
  const speedRef = useRef(150);
  const runningRef = useRef(false);

  const send = useCallback(value => {
    const client = clientRef.current;
    if (!client?.connected) return false;
    client.publish(COMMAND_TOPIC, String(value), { qos: 0, retain: false });
    return true;
  }, [clientRef]);

  const stop = useCallback(() => {
    runningRef.current = false;
    setRunning(false);
    send(0);
  }, [send]);

  function start() {
    if (!connected || runningRef.current || speedRef.current === 0) return;
    // Send zero first to arm the receiver, then send the requested speed.
    if (!send(0)) return;
    runningRef.current = true;
    setRunning(true);
    send(speedRef.current);
  }

  useEffect(() => {
    if (!connected) return;
    const timer = window.setInterval(() => {
      if (runningRef.current) send(speedRef.current);
    }, 500);
    const onVisibility = () => {
      if (document.hidden && runningRef.current) stop();
    };
    document.addEventListener("visibilitychange", onVisibility);
    return () => {
      window.clearInterval(timer);
      document.removeEventListener("visibilitychange", onVisibility);
      if (runningRef.current) {
        runningRef.current = false;
        send(0);
      }
    };
  }, [connected, send, stop]);

  function changeSpeed(event) {
    const value = Number(event.target.value);
    speedRef.current = value;
    setSpeed(value);
    if (value === 0 && runningRef.current) stop();
    else if (runningRef.current) send(value);
  }

  return (
    <section className="panel motor-control">
      <h2>Motor speed</h2>
      <label htmlFor="motor-speed">
        Requested PWM · {speed} / 255 ({Math.round(speed / 255 * 100)}%)
      </label>
      <input id="motor-speed" type="range" min="0" max="255" step="1"
        value={speed} onChange={changeSpeed} />
      <div className="motor-buttons">
        <button onClick={start} disabled={!connected || running || speed === 0}>
          Start
        </button>
        <button onClick={stop} disabled={!connected}>Stop</button>
      </div>
      <p>Command {running ? "active" : "stopped"} · ESP32 PWM · {
        Number.isFinite(actualPwm) ? actualPwm : "No data"
      }</p>
      <p>Hold the local enable switch before starting. Stop if the reported
        PWM does not match the request.</p>
    </section>
  );
}
