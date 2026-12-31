polymc(6)


# NAME

polymc - a launcher and instance manager for Minecraft.


# SYNOPSIS

*polymc* [OPTIONS...]

*polymc* [GLOBAL OPTIONS...] <command> [action] [ARGUMENTS...] [OPTIONS...]


# DESCRIPTION

PolyMC is a custom launcher for Minecraft that allows you to easily manage
multiple installations of Minecraft at once. It also allows you to easily
install and remove mods by simply dragging and dropping.
Here are the current features of PolyMC.

# OPTIONS

*-d, --dir*=DIRECTORY
	Use DIRECTORY as the PolyMC root.

*-l, --launch*=INSTANCE_ID
	Launch the instance specified by INSTANCE_ID.

*-h, --help*
	Display help text and exit.

*-v, --version*
	Display program version and exit.

*-a, --profile*=PROFILE
	Use the account specified by PROFILE (only valid in combination with --launch).

*-s, --server*=ADDRESS
	Join the Minecraft server specified by ADDRESS on launch (only valid in
	combination with --launch). Accepted forms are _host_, _host:port_,
	_[ipv6]_, and _[ipv6]:port_, with port in 1..65535.

*--json*
	Emit machine-readable JSON on standard output. For CLI commands and errors,
	standard output contains exactly one JSON document. Errors use the shape
	{"error":{"code":"...","exitCode":N,"message":"..."}}. Logs and human error
	messages remain on standard error.

*-q, --quiet*
	Suppress non-error output on standard output and standard error. Errors are
	still printed. When combined with *--json*, JSON results are still printed
	to standard output.

# COMMANDS

CLI commands use the form:

	*polymc* [global options] <group> <action> [arguments] [options]

Standalone commands omit <action>. Global options (*-d/--dir*, *--json*,
*-q/--quiet*, *-h/--help*, *-v/--version*) are accepted both before and after
the command. Run *polymc <group> --help* to list the actions in a group, or
*polymc <group> <action> --help* for detailed usage.

Commands run headlessly without opening a window, setup wizard, dialog, or
display server connection, and do not rotate or truncate *PolyMC-\*.log*.
Read-only commands can run alongside an already running PolyMC instance using
the same data folder. Commands that modify launcher data exit with status *7*
if another PolyMC process is already using the same data folder, unless the
command forwards its request to the running instance (in which case exit status
*0* means the message was delivered to the running instance, not that the action
has finished; if the running instance does not answer in time or closes the
connection without answering, the command exits with status *1* because the
request may still be carried out). Commands that select an instance accept an
instance ID or display name; prefix with *id:<ID>* to match an exact instance ID
only when a name is ambiguous.

*info*
	Show launcher version, build platform, resolved data folder, and whether
	another PolyMC process is currently running on that data folder.

# PEER PROTOCOL

A running GUI PolyMC instance listens on a per-data-directory local socket
(LocalPeer) for single-instance coordination and remote control commands.

Each request is framed as a 32-bit big-endian unsigned byte length followed by
a UTF-8 JSON object with strict schema validation:

```
{"command": "<name>", "args": {"<key>": "<value>"}}
```

Unknown top-level fields, non-string argument values, unknown commands, and
unexpected argument keys are rejected. The peer acknowledges every received
message with the 3-byte ASCII string _ack_, followed by a 32-bit big-endian
unsigned byte length and a UTF-8 JSON reply object:

```
{"ok": true, "exitCode": 0, "message": "..."}
```

Supported peer commands:

*activate*
	Bring the running PolyMC main window to the foreground. Takes no
	arguments.

*import*
	Trigger modpack/instance import in the running GUI. Arguments: *path*
	(required non-empty file path or URL).

*launch*
	Launch an instance in the running PolyMC process. Arguments: *id*
	(required instance ID), *server* (optional validated server address),
	*profile* (optional account identifier), *mode* (optional: _online_,
	_offline_, or _demo_; defaults to _online_), *offlineName* (optional
	player name for offline/demo mode; requires *noninteractive* set to
	_true_), *noninteractive* (optional: _true_ or _false_; when _true_,
	performs all checks headlessly without opening dialogs and reports
	errors in the reply).

*kill*
	Force-terminate a running instance without showing a confirmation dialog.
	Arguments: *id* (required instance ID).

*pause*
	Suspend a running instance. Arguments: *id* (required instance ID).

*resume*
	Resume a paused instance. Arguments: *id* (required instance ID).

# EXIT STATUS

*0*
	Success (*ok*).

*1*
	General failure (*general-failure*).

*2*
	Usage or syntax error (*usage-error*).

*3*
	Requested resource not found, such as an unknown instance ID (*not-found*).

*4*
	Network failure (*network-failure*).

*5*
	Instance launch failure (*launch-failure*).

*6*
	Authentication failure (*auth-failure*).

*7*
	Another PolyMC process is already running on the same data folder and the
	action cannot be performed safely (*already-running*).

*8*
	User action needed, such as blocked mods or an interactive prompt that
	requires an explicit flag (*user-action-needed*).

# BUGS

https://github.com/PolyMC/PolyMC/issues

# RESOURCES

GitHub: https://github.com/PolyMC/PolyMC

Main website: https://polymc.org

# AUTHORS

PolyMC Contributors
