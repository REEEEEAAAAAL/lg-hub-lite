/* MinGW may inject a second RT_MANIFEST through the compiler driver.
   Keep the application's DPI and Common Controls manifest. */
SECTIONS {
    /DISCARD/ : { *default-manifest.o(.rsrc .rsrc$*) }
}
INSERT BEFORE .rsrc;
