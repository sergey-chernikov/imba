# imba
Dear imgui + BitcoinArmory = modern multi-platform wallet for bitcoin (and more)

The main purpose of this project is a seamless transition from Qt GUI of BitcoinArmory
and Bitcoin core, and getting rid of Python hell in BA.

There's a messenger bot capability (currently Telegram) which is now used only for
notifications, but potentially is suitable for a wide range of scripting and automation
tasks including CEXs support, also serving as remote UI.

Currently only Windows + OpenGL back-end supported, though any other imgui-supported
back-end can be added (I'm thinking of adding Linux+SDL3 and OSX+OpenGL next, for the
latter testers are demanded, maybe Android will follow after those). Even on not a
top-rated 6y.o. gaming laptop it easily provides 40+fps giving CPU load around 1%.

## Building
There's a custom Python-based build system used here, which is built into ConvoLib
(originated from BlockSettle). I guess some of my further steps here will be
switching to Conan. But currently it's as easy as:
1. `python generate.py debug` or `python generate.py release`
2. Some Python packages will need to be installed by `pip` - you will get prompt on failure
3. After waiting for quite some time while 3rd-party components are being built,
   run the build of the project with your build system:
 * on Windows it's just opening .sln file in `debug` or `release` dir
 * on Linux/whatever it's `cd debug && make -j4`
4. The resulting binary can be found in the `build` dir

## Running
Currently the pre-built configuration in JSON format (with optional curly brackets around)
is required, as imba doesn't have own UI settings, yet. Minimal settings file is quite simple though:
```
"bitcoin": { "network":"mainnet", "rpc": {
  "host":"127.0.0.1", "port":"8332", "user":"<rpcuser>",
  "password": "<rpcpassword>"
}},

```
You can also turn fps tracker on by adding:
```
"UI": {"fps": true},
```
Then run the binary with the settings file as an argument. In order to troubleshoot,
the following 2 params might be useful:
```
"log_file": "imba.log",
"dump_API": true,
```

In any trouble, don't hesitate to open an issue or PR on github.
