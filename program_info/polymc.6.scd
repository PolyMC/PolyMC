polymc(6)


# NAME

polymc - command-line interface and launcher for Minecraft (*polymc-qt* is the graphical interface).


# SYNOPSIS

*polymc* [GLOBAL OPTIONS...] <command> [OPTIONS...]

*polymc-qt* [OPTIONS...]


# DESCRIPTION

PolyMC is a custom launcher for Minecraft that allows you to easily manage
multiple installations of Minecraft at once. *polymc* provides a widget-free
command-line interface; *polymc-qt* launches the graphical desktop interface.


# GLOBAL OPTIONS

*-d, --dir* DIRECTORY
	Use DIRECTORY as the PolyMC data folder (use '.' for current directory).

*--json*
	Format output as JSON.

*-q, --quiet*
	Suppress non-error output.

*-h, --help*
	Display help text and exit.

*-v, --version*
	Display program version and exit.

*-l, --launch* INSTANCE
	Shorthand for *polymc launch* INSTANCE (accepts *-a/--profile* and *-s/--server*).

*-I, --import* SOURCE
	Shorthand for *polymc install* SOURCE.


# COMMANDS

*gui* [ARGS...]
	Launch the *polymc-qt* graphical interface.

*info*
	Show launcher version, resolved data directory, and whether another PolyMC
	process holds the data directory lock.

*list* [*-g, --group* NAME]
	List installed instances.

*create* NAME *--mc* VERSION [*--loader* forge|neoforge|fabric|quilt|liteloader] [*--loader-version* VERSION] [*-g, --group* NAME]
	Create a vanilla or modded instance.

*copy* SOURCE NAME [*--no-saves*] [*--keep-playtime*]
	Copy an existing instance.

*delete* INSTANCE [*--permanent*]
	Move an instance to trash, or delete it permanently with *--permanent*.

*account list*
	List configured accounts.

*account add-offline* USERNAME
	Add an offline account.

*account add-microsoft*
	Sign in with a Microsoft account using OAuth device-code flow.

*account set-default* ACCOUNT
	Set the default account.

*account remove* ACCOUNT
	Remove an account.

*fetch* SOURCE *-o, --output* FILE [*--fetch-cf-key*]
	Download a modpack archive from an HTTP(S) URL, *modrinth:<slug>[@version]*,
	or *curseforge:<id|slug>[@version]* to FILE.

*import* ARCHIVE [*-n, --name* NAME] [*-g, --group* NAME] [*--update* INSTANCE] [*--allow-blocked*] [*--fetch-cf-key*]
	Import a local MultiMC, Modrinth (.mrpack), or CurseForge archive, or
	update an existing INSTANCE in place (preserving *saves/*).

*install* SOURCE [*-n, --name* NAME] [*-g, --group* NAME] [*--allow-blocked*] [*--fetch-cf-key*]
	Install a modpack from a local archive, URL, Modrinth, or CurseForge
	(executes *fetch* followed by *import* in-process).

*update* INSTANCE SOURCE [*--allow-blocked*] [*--fetch-cf-key*]
	Update an existing INSTANCE in place from a local archive, URL, Modrinth,
	or CurseForge while preserving *saves/* (executes *fetch* followed by
	*import --update* in-process).

*launch* INSTANCE [*-a, --profile* ACCOUNT] [*-s, --server* ADDRESS] [*--offline*] [*--offline-name* NAME] [*--demo*]
	Launch an instance headlessly.


# EXIT STATUS

*0*
	Success.

*1*
	General failure.

*2*
	Usage or argument error.

*3*
	Target instance, archive, or account not found.

*7*
	Another PolyMC process is already using the data directory.


# BUGS

https://github.com/PolyMC/PolyMC/issues


# RESOURCES

GitHub: https://github.com/PolyMC/PolyMC

Main website: https://polymc.org


# AUTHORS

PolyMC Contributors
