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
