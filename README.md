# Crumb

Crumb is a centralized version control system for game projects with massive content files. It supports content chunking to reduce merge collisions and prevent data loss, exclusive file locking, and also has support for high-churn or large intermediate files where you only need to store limited history.
Everything is configurable to your project!

The server portion is `crumbd` which tracks changes between files and is run on a remote server. The client is `crumb`, and it keeps a workspace of read-only files that need to be checked out (claimed) before they can be edited.

If you run into any issues, feel free to submit a PR or an issue ticket!

## Building

Crumb requires with CMake 3.30+, Clang or MSVC supporting C++23, and vcpkg.

An example of a Linux build:

```
cmake --preset linux-dev

# To build everything
cmake --build --preset linux-dev

# Or, you could just build the server and client
cmake --build --preset linux-dev --target crumbd crumb

# To run tests:
ctest --preset linux-dev
```

## Setup and Usage

These instructions are assuming that you have `crumb` and `crumbd` aliased to the compiled executables.
Note that this is not like initializing a Git repo. This is creating a server (which should not be created near your project files), linking clients, and uploading
your project files to a depot.

Setting up the server is fairly straightforward:
```
# Creates the root dir to store the depots in, databases and metadata files. This also creates an admin user,
# printing its token out.
crumbd init -Root /srv/crumb

# Create a depot and a Main stream (will be accessed as `//SomeDepot/Main`)
crumbd depot create SomeDepot -Root /srv/crumb

# Create user accounts
crumbd user create ethan -Root /srv/crumb

# Issue an access token for any accounts
crumbd user token ethan -Root /srv/crumb
```

Note that issuing a token for a user or creating a new user can be done while the server is active.

### Creating a TypeMap
A TypeMap is a way for Crumb to tell how different file types should be handled.

An example TypeMap might be:
```
TypeMap = {
	// Takes an exclusive lock, so it can only be checked out by a single person at a time. The default, so funtionally the same as `Binary`.
	"//.../*.ktx2" = "Binary+Exclusive"

	// Disables the default lock so multiple workspaces can checkout the file at the same time, merging when required.
	"//.../*.slop" = "Binary-Exclusive"
	
	// Note that `Text` is by default not-exclusive, but can be `Text+Exclusive`. Since it is not exclusive by default,
	// `Text-Exclusive` is not a valid type as there is no flag to remove.
	"//.../*.cdf" = "Text"
	
	// There is also `KeepHead`, which tells the server to retain the stored data for only the newest N revisions of the file.
	// Older revisions keep the information about their CL. This is intended for large or baked files.
	"//SubDir/.../Intermediate/Bake/..." = "Binary+KeepHead=4"
```

Which can be applied or reapplied using the following command:
```
crumbd typemap -Root /srv/crumb -File ~/Path/To/Typemap.cdf 
```

### Assigning Permissions
In Crumb, you can assign permission levels to users. By default, only the admin has permissions to read or write.
An example permissions file might be:

```
Permissions = [
	// This must be at the top, otherwise it will override any permissions above it.
	// This acts as a catch-all for users.
	{ User = "*", Level = "Read", Pattern = "//..." }
	
	// This is for some individual user, where you might want to limit their write from a certain folder.
	{ User = "bob", Level = "Write", Pattern = "//Game/Main/..." }
	{ User = "bob", Level = "Read", Pattern = "//Game/Main/Important/..." }
	
	// Make sure to always set your admin user permissions to be able to modify your setup away from the server.
	{ User = "admin", Level = "Admin", Pattern = "//..." }
]
```

And apply it using the following:
```
crumbd permissions -Root /srv/crumb -File ~/Path/To/Permissions.cdf
```



### Ignoring files
To ignore files and folders, put a `.crumbignore` file in each workspace root folder with the paths to the folders or files you want to omit.

### Serve and connect clients
The crumbd server can either be started manually or be routed through a systemd unit. Note that crumbd currently only serves to `127.0.0.1` (localhost), and needs to be proxied or tunnelled to be public.
```
crumbd serve -Root /srv/crumb -Port 2786
```

## Client Setup

After creating the user accounts and their login tokens, you can login to the server.

```
crumb login -Server <server-ip> -Token <user-token>
```

Which can then be used to bind a project folder as a workspace.
```
cd ~/Projects/MyProject
crumb workspace create MyProject -Stream //SomeDepot/Main -Server <server-ip>
```

And adding directories or files is the same as git.
```
crumb add .
crumb add some/file.txt
```

To finally submit a CL,

```
crumb submit -Description "Initial crumb CL"
```



## Server Operations

### Deleting a file
To delete a file, the most likely command you would need is `delete`. Thus marks the file as deleted, retaining its history.
```
crumbd delete nyancat.txt
```

To remove any trace of a file or path, you can use the dangerous (but useful!) `obliterate` command.
```
crumbd obliterate secret/private_key
```

Where the disk space can be freed up immediately after a call to `crumbd gc`.

### Adding files and folders
To add a file to a CL, use the `add` command.
```
crumb add text.txt

# or add all files
crumb add .
```

Which can then be submitted using
```
crumb submit -Description "I made some changes"
```

### Serving the read-only web frontend
To make navigation and viewing changes easier, there is also an extremely lightweight web frontend (single HTML, CSS and JS file).
There is a small api that is included in crumbd for this, and can be enabled using a flag when running `crumbd serve`.

Assuming you copied the HTML, CSS and JS file to `/var/www/crumb`, you can use:

```
crumbd serve -Root /srv/crumb -WebPort 8080 -WebDir /var/www/crumb
```

which can then be served by `nginx` or similar.


## Third Party
I would like to thank the contributors and maintainers for these excellent libraries used in Crumb!

| Name                 | License           | Link 																| Usage																				|
| -------------------- | ----------------- | ------------------------------------------------------------------ | ----------------------------------------------------------------------------------|
| zstd 				   | BSD for Zstd      | [repo link](https://github.com/meta/zstd)							| Per-chunk compression															  	|
| blake3 			   | Apache 2.0 / CC0  | [repo link](https://github.com/BLAKE3-team/BLAKE3)					| Cryptographic hashing for content and chunk integrity							  	|
| sqlite3 			   | Public Domain	   | [repo link](https://github.com/sqlite/sqlite)						| Metadata, small chunk storage, workspace state (have list, etc.)				  	|
| argon2 			   | Apache 2.0 / CC0  | [repo link](https://github.com/p-h-c/phc-winner-argon2)			| Password hashing (not used yet, currently only token auth)						|

## Design

The design is in [Docs/Design](Docs/Design/README.md), starting with the [Overview](Docs/Design/Overview.md). Code style, modules and the build are in [Code and build](Docs/Design/Code.md).
