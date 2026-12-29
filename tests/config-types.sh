#!/bin/sh
# Checks that cglame uses the defaults for values of the wrong type.
# Usage: config-types.sh CGLAME, with GLAME_PLUGIN_PATH and GLAME_SCRIPT_PATH
# set to the build directory.

cglame=$(realpath "$1") || exit 1

mkdir -p ~/.cache
HOME=$(mktemp -d ~/.cache/glame-home.XXXXXX) || exit 1
export HOME
trap 'rm -rf "$HOME"' EXIT
cd "$HOME" || exit 1

cat > .glamerc <<'END'
(define glame-config
'((swapfile/defaultpath 1 2)
  (swapfile/maxundo . "five")
  (swapfile/maxlru 2048)
  (swapfile/maxvm . 100000000000000000000)
  (filter/wbufsize 1 2)
  (audio_io/input_rate . "fast")
  (audio_io/output_plugin . 5)
  (audio_io/output_dev "a" "b")
  (test/number . 7)
  (test/string . "seven")
  (test/list 7)
  (test/complex . 1+2i)))
END

# The C API is not exported to Scheme, so call it through the FFI.
cat > test.scm <<'END'
(use-modules (system foreign) (system foreign-library))
(define (getter name type)
  (let ((proc (foreign-library-function #f name #:return-type type
					#:arg-types (list '* type))))
    (lambda (key default) (proc (string->pointer key) default))))
(define get-long (getter "glame_config_get_long_with_default" long))
(define get-double (getter "glame_config_get_double_with_default" double))
(define (get-string key default)
  (pointer->string
    ((getter "glame_config_get_string_with_default" '*)
     key (string->pointer default))))
(define (device-of plugin)
  (let loop ((params (filter-params (filter-new (plugin-get plugin)))))
    (if (string=? (param-label (car params)) "device")
	(param-value (car params))
	(loop (cdr params)))))
(define default-device
  (pointer->string
    ((foreign-library-function #f "glame_config_default_device"
			       #:return-type '* #:arg-types '(*))
     (string->pointer "audio_out"))))
(define bufsize
  (car (parse-c-struct (foreign-library-pointer #f "_GLAME_WBUFSIZE")
		       (list int))))

(write
  (list 'result
	(gpsm-set-max-saved-ops! -1) bufsize
	(string=? (device-of "audio_out") default-device)
	(map (lambda (key) (get-long key 3))
	     '("test/number" "test/string" "test/list" "test/complex"
	       "swapfile/maxvm"))
	(map (lambda (key) (get-double key 0.5))
	     '("test/number" "test/string" "test/list" "test/complex"))
	(map (lambda (key) (get-string key "x"))
	     '("test/number" "test/string" "test/list"))
	; What the user wrote stays.
	(glame-config-get 'swapfile/maxundo)))
(newline)
END

"$cglame" -c swap test.scm > log 2>&1
status=$?
cat log
[ $status -eq 0 ] &&
	grep -qxF '(result 5 1024 #t (7 3 3 3 3) (7.0 0.5 0.5 0.5) ("x" "seven" "x") "five")' log
