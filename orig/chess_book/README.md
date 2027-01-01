# Sources of the opening book

These are the text files from which the opening book of Ken Thompson's chess program was
made. They were found on a tape of the Unix users' group from 1977
(`Applications/Usenix_77/ug091377.tar.gz` in the
[Unix Archive](https://www.tuhs.org/Archive/), directory `3/ken/chess_book`). The files
are unchanged.

 - Files with numbers for names, from `1` to `9.9`, contain the openings, one or several
   per file. They can be read as they are. The notation is explained in
   [the article](../../ABOUT.md#the-sources).
 - `book` is the compiler. Only this PDP-11 binary survived.
 - `v6.patch` isn't from the tape. It removes the moves that were added after Version 6
   Unix, in case you need exactly the book that came with it.

## Compiling the book

The compiler can be run in the [Apout](https://github.com/DoctorWkt/Apout) simulator. The
variable `APOUT_ROOT` has to point to a copy of the V6 file system. Run this in a copy of
this directory:

    chmod +x book
    apout ./book 1 1.5 2 3 3.5 3.6 4 4.5 5.1 6 6.5 6.6 7 9 9.9

The result is a file called `tree`, which is identical to `../book`. To get the V6
version, run `patch -p1 < v6.patch` first. Its MD5 sum is
`a902d86656e8fc4c727ecf0ca9f22040`.
