cmake -S . -B build
cmake --build build --config Release -j4
rm ~/.local/bin/meowgit
ln -n build/meowgit ~/.local/bin/meowgit
