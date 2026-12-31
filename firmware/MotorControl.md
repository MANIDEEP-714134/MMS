# Motor control setup

The dashboard sends integer PWM values from 0 to 255 on
`machine_monitor/machine_01/motor/command`. The ESP32 reports the applied
PWM in `motor_pwm` every five seconds. PWM is not measured shaft speed.

No GPIO27 enable switch is required. Verify the driver accepts PWM on
GPIO25 and direction inputs on GPIO26 and GPIO14. Check the driver and
motor ratings and wiring with power disconnected.

Flash `MachineMonitorRemote.ino` and open the dashboard. The slider at
zero stops the motor. Move it above zero to request PWM. After a timeout
or reconnection, return the slider to zero before raising it again.

The firmware stops on lost communication or after three seconds without
a command. The dashboard sends the slider value every 500 ms while visible
and requests zero when hidden.

The public EMQX broker allows other users to publish commands. Do not use
this public setup to operate hazardous machinery. Real equipment needs
independent hardware safety controls and an appropriate machine safety design.
