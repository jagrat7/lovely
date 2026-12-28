# Lovely documentation

New here? Start with the [front page](../README.md).

## Using Lovely

- [Installing and removing](installing.md)
- [Running it from the command line](command-line.md): showing wallpapers, every
  setting, drawing without a window, the `lwe` command
- [Controlling it while it runs](control-socket.md): sending commands from a script or
  another program
- [Troubleshooting](troubleshooting.md)

## Working on Lovely

- [Building](building.md)
- [Testing](testing.md)
- [What it can do, and how to check it](features/README.md): one page for each feature, with
  a check to run in the real engine
- [Finding what uses memory and time](profiling.md)
- [How it differs from upstream](differences-from-upstream.md)
- [Architecture](ARCHITECTURE.md): how the pieces fit together, and where to start reading
- [Fork map](FORK-MAP.md): every change and where it is in the code, every option and
  command, and which parts can be reused on their own

## Wallpaper file formats

Notes on Wallpaper Engine's files, worked out by looking at them:

- [scene.json](JSON_FORMAT.md): [camera](rendering/CAMERA_SETTINGS.md),
  [general settings](rendering/GENERAL_SETTINGS.md) and [objects](rendering/OBJECTS.md)
- [Textures](textures/TEXTURE_FORMAT.md)
- [Models and puppets (.mdl)](rendering/MDL_FILES.md)
- [What is still wrong in the OS Waves wallpaper](OS-Waves-rendering-issues.md)
