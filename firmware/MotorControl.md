# Motor control setup

The dashboard sends integer PWM values from 0 to 255 on
`machine_monitor/machine_01/motor/command`. The ESP32 reports its applied
command in the existing `motor_pwm` telemetry field every five seconds.
This is the commanded PWM, not a measurement of shaft speed.

1. With power disconnected, connect a normally-open local enable switch
   between GPIO27 and GND. The sketch uses the internal pull-up.
2. Verify your driver accepts PWM on GPIO25 and the direction inputs on
   GPIO26 and GPIO14. Check the driver and motor ratings and wiring.
3. Flash `MachineMonitorRemote.ino`. Start with the local switch released.
4. For a supervised low-voltage bench test, hold the enable switch while
   the dashboard slider is at zero. Move the slider to request PWM. Return
   it to zero or release the switch to stop.

The firmware disarms on a lost connection or after 3 seconds without a
command. After a timeout or release of the local switch, hold the switch
and return the slider to zero before raising it again. The dashboard sends
the slider value every 500 ms while visible. Hiding the page requests zero.

The public EMQX broker allows other users to publish commands. Use it only
for nonhazardous bench demonstrations. A GPIO switch and software timeout
are not safety-rated stops. Use an independent hardware cutoff and appropriate
machine safety engineering for real equipment.
