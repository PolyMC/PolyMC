polymc(6)


# NAME

polymc - a launcher and instance manager for Minecraft.


# SYNOPSIS

*polymc* [OPTIONS...]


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
	Join the specified server ADDRESS on launch (only valid in combination with --launch).

*-a, --profile*=PROFILE
	Use the account specified by PROFILE (only valid in combination with --launch).

*-I, --import*=FILE
	Import instance from specified zip FILE (local path or URL).

*-h, --help*
	Display help text and exit.

*-v, --version*
	Display program version and exit.

# EXIT STATUS

*0*
	Success

*1*
	Failure (syntax or usage error; configuration error; unexpected error).

# BUGS

https://github.com/PolyMC/PolyMC/issues

# RESOURCES

GitHub: https://github.com/PolyMC/PolyMC

Main website: https://polymc.org

# AUTHORS

PolyMC Contributors
