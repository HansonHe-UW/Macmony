#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
studio="/Applications/Android Studio.app/Contents"
export JAVA_HOME="$studio/jbr/Contents/Home"
kotlin="$studio/plugins/Kotlin/kotlinc"
dest=build/install-root/opt/hr
mkdir -p "$dest"
"$JAVA_HOME/bin/java" -cp "$kotlin/lib/*" org.jetbrains.kotlin.cli.jvm.K2JVMCompiler \
    -jvm-target 17 -kotlin-home "$kotlin" -no-reflect "$UPSTREAM"/shared/src/{commonMain,jvmMain}/kotlin/*.kt installer/Install.kt installer/Sign.kt -d "$dest/installer.jar"
cp "$kotlin/lib/kotlin-stdlib.jar" "$dest/"
