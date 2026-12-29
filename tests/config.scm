; Configuration written to and read back from ~/.glamerc.
; The C API is not exported to Scheme, so call it through the FFI.

(use-modules (rnrs bytevectors) (system foreign) (system foreign-library))

(define (config-proc name return-type . arg-types)
  (foreign-library-function #f name
			    #:return-type return-type #:arg-types arg-types))
(define config-load (config-proc "glame_config_load" void))
(define config-sync (config-proc "glame_config_sync" void))
(define config-set-string
  (config-proc "glame_config_set_string" void '* '*))
(define config-apply (config-proc "glame_config_apply" void))
(define config-default-device
  (config-proc "glame_config_default_device" '* '*))
(define config-set-cache (config-proc "glame_config_set_cache" void long))
(define config-set-long (config-proc "glame_config_set_long" void '* long))
(define config-set-double
  (config-proc "glame_config_set_double" void '* double))
(define config-get-string (config-proc "glame_config_get_string" int '* '*))
(define config-get-long (config-proc "glame_config_get_long" int '* '*))
(define config-get-double (config-proc "glame_config_get_double" int '* '*))

(define (config-get proc size key)
  (let ((value (make-bytevector size)))
    (and (= 0 (proc (string->pointer key) (bytevector->pointer value)))
	 value)))

; Longer than the buffers for commands, with quotes and a backslash.
(define test-path
  (string-append "/some where/\"file\"\\" (make-string 300 #\x)))

(define (test-config)
  (config-set-string (string->pointer "test/string")
		     (string->pointer test-path))
  (config-set-long (string->pointer "test/long") -1234567)
  (config-set-double (string->pointer "test/double") 0.625)
  (config-sync)
  (set! glame-config '())
  (config-load)
  (list (pointer->string (dereference-pointer
			  (bytevector->pointer
			   (config-get config-get-string (sizeof '*)
				       "test/string"))))
	(bytevector-sint-ref (config-get config-get-long (sizeof long)
					 "test/long")
			     0 (native-endianness) (sizeof long))
	(bytevector-ieee-double-native-ref
	 (config-get config-get-double (sizeof double) "test/double") 0)
	(config-get config-get-long (sizeof long) "test/missing")))

(swtest "Configuration" test-config
	(list test-path -1234567 0.625 #f))

; The engine uses what is configured, but not a plugin without a device.
; Needs any audio output plugin.
(define (device-of plugin)
  (let loop ((params (filter-params (filter-new (plugin-get plugin)))))
    (if (string=? (param-label (car params)) "device")
	(param-value (car params))
	(loop (cdr params)))))
(define (default-device plugin)
  (pointer->string (config-default-device (string->pointer plugin))))

(define (test-apply)
  (let ((before (default-device "audio_out")))
    (glame-config-set! 'swapfile/maxundo 3)
    (glame-config-set! 'audio_io/output_plugin "null")
    (glame-config-set! 'audio_io/output_dev "some device")
    (config-set-cache 64)
    (config-apply)
    (list (gpsm-set-max-saved-ops! -1)
	  (device-of "audio_out")
	  (string=? before (default-device "audio_out"))
	  (default-device "null")
	  (map glame-config-get '(swapfile/maxlru swapfile/maxfds
				  swapfile/maxmaps swapfile/maxvm)))))

(swtest "Applying the configuration" test-apply
	(list 3 "some device" #t "" (list 512 32 64 (* 64 1024 1024))))
