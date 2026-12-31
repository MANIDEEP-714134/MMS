import { useCallback, useEffect, useRef, useState } from "react";

const COMMAND_TOPIC = import.meta.env.VITE_MOTOR_COMMAND_TOPIC ||
  "machine_monitor/machine_01/motor/command";

export default function MotorControl({ clientRef, connected, actualPwm }) {
  const [speed, setSpeed] = useState(0);
  const speedRef = useRef(0);

  const send = useCallback(value => {
    const client = clientRef.current;
    if (!client?.connected) return;
    client.publish(COMMAND_TOPIC, String(value), { qos: 0, retain: false });
  }, [clientRef]);

  useEffect(() => {
    if (!connected) return;
    // Begin at zero and keep the receiver informed while the page is visible.
    send(0);
    const timer = window.setInterval(() => {
      if (!document.hidden) send(speedRef.current);
    }, 500);
    const onVisibility = () => {
      if (document.hidden) {
        speedRef.current = 0;
        setSpeed(0);
        send(0);
      }
    };
    document.addEventListener("visibilitychange", onVisibility);
    return () => {
      window.clearInterval(timer);
      document.removeEventListener("visibilitychange", onVisibility);
      if (speedRef.current !== 0) {
        speedRef.current = 0;
        send(0);
      }
    };
  }, [connected, send]);

  function changeSpeed(event) {
    const value = Number(event.target.value);
    speedRef.current = value;
    setSpeed(value);
    if (connected && !document.hidden) send(value);
  }

  return (
    <section className="panel motor-control">
      <h2>Motor speed</h2>
      <label htmlFor="motor-speed">
        Requested PWM · {speed} / 255 ({Math.round(speed / 255 * 100)}%)
      </label>
      <input id="motor-speed" type="range" min="0" max="255" step="1"
        value={speed} onChange={changeSpeed} disabled={!connected} />
      <p>0 = stop · 255 = full PWM</p>
      <p>ESP32 reported PWM · {
        Number.isFinite(actualPwm) ? actualPwm : "No data"
      }</p>
      <p>{connected
        ? "Hold the local enable switch, then move the slider. If the motor stays off, return the slider to 0 before raising it."
        : "Connect to MQTT to use the slider."}</p>
    </section>
  );
}
