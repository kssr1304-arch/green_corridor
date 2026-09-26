import os

from SCons.Defaults import DefaultEnvironment

env = DefaultEnvironment()

env.Replace(
    COMPILATIONDB_PATH=os.path.join(
        str(env.subst("$SRC_DIR")), "src/NodeMCU", "compile_commands.json"
    )
)
