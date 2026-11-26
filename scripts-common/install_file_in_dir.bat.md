# install_file_in_dir.bat

Meson calls this Windows helper with a source filename or wildcard and a destination directory.
It creates the directory when necessary and copies matching files there, overwriting earlier copies.
Both arguments may contain a literal exclamation mark. It returns zero on success or one on a directory or copy error.
