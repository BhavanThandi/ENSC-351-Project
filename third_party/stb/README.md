# stb_image_write

`stb_image_write.h` (v1.19) from https://github.com/nothings/stb, unmodified.

- Source commit: `6b5799bae8a1fe3792691ef4b72ae26434c3e799` (2026-11-19)
- Downloaded from: https://raw.githubusercontent.com/nothings/stb/6b5799bae8a1fe3792691ef4b72ae26434c3e799/stb_image_write.h
- SHA-256: `5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b`
- License: public domain or MIT, your choice (see `LICENSE`).

Web uses only its JPEG writer (`stbi_write_jpg_to_func`) to turn Vision's frames into the
webpage's video (`src/web/jpeg_encode.c`). The implementation is compiled once, in
`stb_image_write_impl.c`, as its own library (`robot_stb`) with warnings off, so `-Werror` applies
to our code and not to this file. Nothing else needs to be installed on the board.

To update: download the file at a newer commit, run the tests (`ctest`), and change the commit
and hash above.
