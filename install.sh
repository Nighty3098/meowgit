cmake -S . -B build
cmake --build build --config Release -j4
ln -n build/meowgit ~/.local/bin/meowgit
