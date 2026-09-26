import os

from SCons.Defaults import DefaultEnvironment

env = DefaultEnvironment()

env.Replace(
    COMPILATIONDB_PATH=os.path.join(
        str(env.subst("$SRC_DIR")),
        "src/ESP32_Backend_Junction",
        "compile_commands.json",
    )
)
