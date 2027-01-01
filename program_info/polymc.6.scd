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

# OPTIONS

*-d, --dir*=DIRECTORY
	Use DIRECTORY as the PolyMC root (use '.' for current directory).

*-l, --launch*=INSTANCE_ID
	Launch the instance specified by INSTANCE_ID.

*-s, --server*=ADDRESS
	Join the Minecraft server specified by ADDRESS on launch (only valid in
	combination with --launch). Accepted forms are _host_, _host:port_,
	_[ipv6]_, and _[ipv6]:port_, with port in 1..65535.

*-a, --profile*=PROFILE
	Use the account specified by PROFILE (only valid in combination with --launch).

*-I, --import*=FILE
	Import instance from specified zip FILE (local path or URL).

*-h, --help*
	Display help text and exit.

*-v, --version*
	Display program version and exit.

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

*modpack import* <source> [options]
	Import a MultiMC, Modrinth (.mrpack), CurseForge, or Technic modpack from a
	local archive path or HTTP(S) URL without opening the GUI. The legacy
	*-I*/*--import* option forwards the import to an already running PolyMC
	window if one is open on the same data folder (exiting with status *0* once
	delivered), and otherwise runs this command headlessly (cannot be combined
	with *-l*/*--launch*). Options: *-n, --name* <name>, *-g, --group* <group>,
	*--allow-blocked*, *--allow-untrusted*, *--fetch-curseforge-key*. Fails with
	exit status *8* and the list of affected mods and URLs when blocked or
	untrusted mods are detected unless the corresponding flag is given; the
	untrusted mods check only covers CurseForge and Modrinth packs. When no
	CurseForge API key is configured, CurseForge packs fail with exit status *8*
	unless *--fetch-curseforge-key* is passed to fetch and save the official
	launcher key.

*modpack install* <platform>:<pack>[@version] [options]
	Resolve and install a modpack from *curseforge* (or *cf*, *flame*),
	*modrinth* (or *mr*), *ftb*, *atlauncher* (or *atl*), *technic*, or *gtnh*.
	Options: *-n, --name* <name>, *-g, --group* <group>, *--allow-blocked*,
	*--allow-untrusted*, *--fetch-curseforge-key*, *--share-code* <code>
	(ATLauncher), *--optional-mod* <name> (ATLauncher, repeatable),
	*--optional-mods* <default|recommended|none> (ATLauncher),
	*--loader-version* <version|recommended> (ATLauncher), *--java* <major>
	(GTNH). CurseForge packs with third-party distribution disabled fail with
	exit status *8* without bypassing the opt-out.

*modpack optional-mods* atlauncher:<pack>[@version]
	Read-only command that fetches an ATLauncher pack version manifest and
	lists its optional mods, default/recommended flags, groups, dependencies,
	and warnings.

*modpack update* <instance> <source> [options]
	Update an existing instance (by ID or unique name) in place from a local
	modpack archive or HTTP(S) URL. Requires *-y*/*--yes* because updating in
	place can delete or replace worlds and settings that were shipped with the
	old pack; copy or back up the instance first. Options: *-y, --yes*,
	*--allow-blocked*, *--allow-untrusted*, *--allow-missing-index*,
	*--fetch-curseforge-key*.

*launch start* <instance> [OPTIONS...]
	Launch the instance identified by <instance>. Account, offline, and demo
	eligibility follow the same rules as the GUI (for example, an account is
	still required for offline or demo launches, accounts that do not own
	Minecraft can only launch in demo mode, and demo mode requires Minecraft
	1.3.1 or newer). The _instance_ argument may be an instance ID, exact
	display name, or *id:<ID>* (ambiguous matches exit *2*). When no other
	PolyMC process holds the data folder, the launcher runs headlessly until
	the game exits: game exit status *0* maps to PolyMC exit status *0*,
	while any launch error, crash, or non-zero game exit maps to PolyMC exit
	status *5* (*launch-failure*) with the exact game exit code and
	*crashed*/*aborted* flags reported in output (and JSON *error.details*).
	Signal handling for *SIGINT* / *SIGTERM* (or *Ctrl+C* / *Ctrl+Break* on
	Windows) depends on the launch phase and keeps catching signals until the
	single final result is written: before the game starts, the first signal
	aborts immediately; while the game is running, the first signal asks it
	to exit cleanly via *QProcess::terminate()* (sending *SIGTERM* on Unix so
	worlds can finish saving; on Windows it posts *WM_CLOSE* to the game's
	windows, which a console-only Java process without a window may ignore)
	and keeps waiting, while a second signal force-kills the game; after the
	game has ended, the first signal waits for any post-exit command to
	finish and a second signal aborts it. When another PolyMC GUI is already
	running, the request is forwarded non-interactively via peer IPC unless
	*--wait* or *--log-stdout* is given (which exits *7*).

	*-a, --profile* <account>
		Select account by profile ID, profile name, or display name.
		Ambiguous names fail with exit status *2*.

	*-s, --server* <address>
		Join server on launch (_host_, _host:port_, _[ipv6]_, or
		_[ipv6]:port_, port 1..65535).

	*--offline*
		Launch in offline mode using the same account rules as the GUI.
		Cannot be combined with *--demo*.

	*--offline-name* <name>
		Custom player name for *--offline* or *--demo* launches. Rejected
		in online mode or when empty/containing control characters.

	*--demo*
		Launch in demo mode (requires Minecraft 1.3.1+ and an account).

	*-w, --wait*
		Wait for the game to exit. Refuses to forward to an already
		running PolyMC (exits *7*).

	*--log-stdout*
		Send censored launcher and game log lines to standard output.
		In plain mode, lines stream directly to stdout as they arrive.
		When combined with *--json*, stdout still emits exactly one JSON
		document containing a *"log"* array of lines and a *"logTruncated"*
		boolean (at top level on success, or inside *"error.details"* on
		failure), bounded by the instance's console max-lines setting.
		Refuses to forward to an already running PolyMC (exits *7*).

*launch kill* <instance> *--yes*
	Force-terminate a running Minecraft instance managed by an already
	running PolyMC process. Requires *-y* / *--yes* (otherwise exits *8*)
	because killing a running game can corrupt world data. Exits *3* if the
	instance does not exist or *1* if it is not running.

*launch pause* <instance>
	Suspend a running Minecraft instance managed by an already running
	PolyMC process. Exits *3* if the instance does not exist or *1* if it is
	not running, already paused, or cannot be suspended.

*launch resume* <instance>
	Resume a paused Minecraft instance managed by an already running PolyMC
	process. Exits *3* if the instance does not exist or *1* if it is not
	running or not paused.

*instance list* [*-g*, *--group*=_NAME_]
	List installed instances with their ID, display name, Minecraft version,
	enabled mod loaders, and group. Read-only.

	Other *instance* commands accept an instance ID, display name, or
	*id:<ID>* for <instance> (or <source>). If an unprefixed value matches
	more than one instance (including when it matches one instance's ID and
	another instance's display name), the command fails with status *2* and
	lists the matching IDs; pass *id:<ID>* to match by exact instance ID
	only.

*instance create* <name> *-m*, *--minecraft*=_VERSION_ [*-l*, *--loader*=_NAME_] [*--loader-version*=_VERSION_] [*-g*, *--group*=_NAME_] [*-i*, *--icon*=_KEY_] [*--offline*]
	Create a vanilla or modded instance. Supported loaders are *forge*,
	*neoforge*, *fabric*, *quilt*, and *liteloader*. When *--loader-version* is
	omitted, the recommended or latest compatible version is selected.

*instance copy* <source> <name> [*-g*, *--group*=_NAME_] [*-i*, *--icon*=_KEY_] [*--no-saves*] [*--keep-playtime*]
	Copy an existing instance identified by ID, display name, or *id:<ID>*.

*instance rename* <instance> <new-name>
	Rename an instance's display name.

*instance delete* <instance> *-y*, *--yes* [*--permanent*]
	Delete an instance. Moves the instance folder to the system trash by
	default, or deletes it permanently with *--permanent*. Requires *--yes*
	(exits with status *8* otherwise).

*instance group* <instance> [<group> | *--clear*]
	Assign an instance to a group or remove it from its group with *--clear*.

*instance icon* <instance> <icon>
	Set an instance's icon to a built-in or custom icon key.

*instance notes* <instance> [<text> | *-f*, *--file*=_PATH_ | *--clear*]
	Set an instance's notes from inline text or a UTF-8 file, or clear them.

*instance component-list* <instance>
	List installed components (UID, name, version, flags) for an instance.
	Read-only.

*instance component-set* <instance> <component> <version> [*--offline*]
	Change the version of an installed component after verifying it against
	version metadata. Accepts component UIDs or aliases (*minecraft*, *forge*,
	*neoforge*, *fabric*, *quilt*, *liteloader*). Deletes any custom patch file
	for that component after the change is saved. Refuses components that exist
	only as custom patches, legacy *net.neoforged* components (remove and add
	*neoforge* instead), and Minecraft changes incompatible with installed
	loaders, and warns when Minecraft-bound loaders may need updating.

*instance component-add* <instance> <component> [<version>] [*--empty*] [*--name*=_NAME_] [*--offline*]
	Add a component or mod loader to an instance (verifying the version against
	version metadata), or create an empty custom patch with *--empty*.

*instance component-remove* <instance> <component>
	Remove a removable component from an instance.

*instance setting-get* <instance> [<key>]
	Read one or all allowlisted per-instance settings (*java-path*,
	*min-memory*, *max-memory*, *perm-gen*, *jvm-args*, *pre-launch-command*,
	*post-exit-command*, *wrapper-command*). Read-only.

*instance setting-set* <instance> <key> <value>
	Validate and set an allowlisted per-instance setting and enable its matching
	override switch. Place *--* before values starting with *-*, such as JVM
	arguments. When enabling a previously disabled override group, stale saved
	values for sibling settings in that group are cleared and reported on
	standard error so they are not re-enabled unexpectedly.

*instance setting-reset* <instance> [<key> | *--all*]
	Reset one or all allowlisted per-instance settings to global defaults and
	clear override switches when no keys under that group remain overridden.
	Refuses to reset *min-memory* or *max-memory* individually if the default
	would leave minimum memory above maximum memory.

*instance shortcut* <instance> [*-o*, *--output*=_DIRECTORY_]
	Create a desktop launch shortcut for an instance in the Desktop folder or
	the specified output directory. When *-d*/*--dir* is given, the shortcut
	includes *-d* so launching it uses the same data folder. Read-only.

*account list* [*-t, --type*=TYPE]
	List configured accounts (read-only), including each account's list *index*
	(and *authlibServer* in JSON for *authlib-injector* accounts). Optionally
	filter by account type (*msa*, *offline*, or *authlib-injector*). Tokens and
	credentials are never printed. Fails with exit status *1* if an existing
	*accounts.json* is damaged or contains unreadable entries.

*account add-microsoft* [*--timeout*=SECONDS]
	Sign in with a Microsoft account using the OAuth device-code flow. The
	verification URL and user code are written to standard error; under *--json*,
	they are emitted as a single-line JSON object
	{"event":"device-code","verificationUri":"...","verificationUriComplete":"...","userCode":"...","expiresIn":N}
	while standard output receives the final account or error JSON document.
	Diagnostic log lines may appear on standard error around the prompt; scripts
	should scan standard error line by line and skip lines until one parses as a
	JSON object with "event":"device-code". Supports *--timeout* (1-86400
	seconds) and Ctrl+C cancellation. Timeout and Ctrl+C exit with status *6*
	and set *error.details.reason* to *timeout* or *cancelled*; network failures
	before an HTTP response exit with status *4*. Cannot be combined with
	*-q/--quiet*.

*account add-offline* USERNAME [*--ignore-username-rules*]
	Add an offline account with the given username, enforcing standard Minecraft
	username rules (2-16 ASCII letters, digits, or underscores) unless
	*--ignore-username-rules* is passed. Control characters are always rejected
	on the CLI. Follows the same ownership check as the GUI when built with
	strict DRM.

*account remove* ACCOUNT [*-t, --type*=TYPE] [*--index*=N] *-y, --yes*
	Remove the account matching ACCOUNT (profile ID, profile name, or display
	name). Fails with exit status *8* unless *-y/--yes* is passed. Ambiguous
	matches fail with exit status *2*; use a profile ID, *--type*, or *--index*
	(using the *index* from *account list*) to disambiguate. Indexes change
	after every removal: run *account list* again, or remove the highest index
	first.

*account set-default* ACCOUNT [*-t, --type*=TYPE] [*--index*=N]
	Set the default account matching ACCOUNT.

*account clear-default*
	Clear the default account.

*account upload-skin* FILE [*-a, --account*=ACCOUNT] [*-t, --type*=TYPE] [*--index*=N] [*-m, --model*=VARIANT]
	Upload a PNG skin file (local path or *file://* URL) for a Microsoft account
	(defaults to the default account). VARIANT may be *classic* (*steve*) or
	*slim* (*alex*), defaulting to *classic*. Relative paths are resolved from
	the caller's working directory. Ctrl+C cancellation exits with status *1*
	and sets *error.details.reason* to *cancelled*.

*mod* <action> ...
	Manage loader mods for an instance. Actions: *search*, *list*, *add*,
	*update*, *enable*, *disable*, *remove*.

	Here and in *resourcepack*, *texturepack*, *shaderpack*, *datapack*,
	*world*, and *server*, <instance> (and *--instance*) accepts an instance
	ID, *id:<ID>*, or exact display name; an ambiguous match fails with
	status *2* and lists the matching IDs.

	- *search* [query] [--provider modrinth|curseforge] [--source source]
	  [--instance instance] [--mc-version version] [--loader loader]... [--sort field]
	  [--offset n] [--limit n] [--open-source]
	- *list* <instance> [--enabled|--disabled]
	- *add* <instance> <target>... [--file] [--provider modrinth|curseforge]
	  [--source source] [--version id] [--mc-version version]
	  [--loader loader]... [--channel release|beta|alpha]... [--no-deps]
	  [--allow-no-loader]
	- *update* <instance> [item...] [--dry-run]
	  [--metadata-provider modrinth|curseforge] [--metadata-source source]
	  [--try-other-provider] [--include-locked] [--no-deps]
	  (*--dry-run* cannot be combined with *--metadata-provider* or
	  *--metadata-source* because metadata generation writes index files)
	- *enable* <instance> <item>...
	- *disable* <instance> <item>...
	- *remove* <instance> <item>... -y/--yes

*resourcepack* <action> ...
	Manage resource packs for an instance. Supports the same actions and
	options as *mod*, except mod-only *--loader*, *--allow-no-loader*, and
	*--no-deps*.

*texturepack* <action> ...
	Manage legacy texture packs for an instance (*search*, *list*, *add*,
	*enable*, *disable*, *remove*). *update* is not available because legacy
	texture pack folders are not metadata-indexed in PolyMC; remote search
	and download use the resource pack category on Modrinth and CurseForge.

*shaderpack* <action> ...
	Manage shader packs for an instance. Supports the same actions and
	options as *resourcepack*.

*datapack* <action> ...
	Manage data packs for a world. Supports the same actions and options as
	*resourcepack*. All instance actions (*list*, *add*, *update*, *enable*,
	*disable*, *remove*) require *-w, --world* <world> (exact folder name or
	unique display name).

*world* <action> ...
	Inspect worlds in an instance.

	- *list* <instance>

*server* <action> ...
	Manage multiplayer servers stored in an instance's *servers.dat* while
	preserving unknown NBT tags. Modifying commands refuse to run while the
	instance or another PolyMC process is running (exit status *7*).

	- *list* <instance>
	- *add* <instance> <name> <address> [--resource-packs ask|enabled|disabled]
	- *remove* <instance> [target] [--index n] -y/--yes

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
