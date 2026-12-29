; Import of WAV, Ogg Vorbis and MP3, and export with save-eff.

(use-modules (rnrs bytevectors) (srfi srfi-1) (ice-9 binary-ports) (ice-9 iconv))

(define rate 8000)
(define frames 5000)
(define left (map (lambda (i) (- (* 12 i) 30000)) (iota frames)))
(define right (map (lambda (i) (* 100 (modulo i 300))) (iota frames)))

(define (read-bytes fname)
  (call-with-input-file fname get-bytevector-all #:binary #t))

(define (write-bytes fname bytes)
  (call-with-output-file fname
    (lambda (port) (put-bytevector port bytes)) #:binary #t))

; Write the first size bytes of a file to another one.
(define (truncate-file from to size)
  (let ((bytes (make-bytevector size)))
    (bytevector-copy! (read-bytes from) 0 bytes 0 size)
    (write-bytes to bytes)))

; Write a 16 bit stereo WAV file.
(define (write-wav fname left right)
  (define size (* 4 (length left)))
  (call-with-output-file fname
    (lambda (port)
      (define (put-text text)
	(put-bytevector port (string->utf8 text)))
      (define (put-ints width . values)
	(put-bytevector port (sint-list->bytevector
			      values (endianness little) width)))
      (put-text "RIFF")
      (put-ints 4 (+ 36 size))
      (put-text "WAVEfmt ")
      (put-ints 4 16)
      (put-ints 2 1 2)
      (put-ints 4 rate (* 4 rate))
      (put-ints 2 4 16)
      (put-text "data")
      (put-ints 4 size)
      (for-each (lambda (l r) (put-ints 2 l r)) left right))
    #:binary #t))

; libaudiofile and the built-in reader scale samples differently, by 1/32768
; and 1/32767, so allow for the difference.
(define (same-samples? a b)
  (and (= (length a) (length b))
       (not (memq #f (map (lambda (x y) (<= (abs (- x y)) 1.01)) a b)))))

(define (imported-samples item)
  (let* ((fd (sw-open (gpsm-swfile-filename item) O_RDONLY))
	 (vec (sw-read-floatvec fd (gpsm-item-hsize item))))
    (sw-close fd)
    (map (lambda (sample) (* 32767 sample)) (f32vector->list vec))))

; The tracks of a file from top to bottom.
(define (sorted-import fname)
  (sort (gpsm-grp-items (gpsm-import fname))
	(lambda (a b)
	  (< (gpsm-item-vposition a) (gpsm-item-vposition b)))))

; Rate, position and whether the samples are right, for each track in order.
(define (import-tracks fname)
  (map (lambda (item expected)
	 (list (gpsm-swfile-samplerate item)
	       (if (< (gpsm-swfile-position item) 0) 'left 'right)
	       (same-samples? (imported-samples item) expected)))
       (sorted-import fname)
       (list left right)))

(define tracks (list (list rate 'left #t) (list rate 'right #t)))

(write-wav "in.wav" left right)
(swtest "WAV import" (lambda () (import-tracks "in.wav")) tracks)

(save-eff "in.wav" "out.wav" '("null"))
(swtest "Export to WAV" (lambda () (import-tracks "out.wav")) tracks)

; The bytes of the data chunk.
(define (wav-data fname)
  (let* ((bytes (read-bytes fname))
	 (text (bytevector->string bytes "ISO-8859-1"))
	 (chunk (string-contains text "data"))
	 (size (bytevector-u32-ref bytes (+ chunk 4) (endianness little)))
	 (data (make-bytevector size)))
    (bytevector-copy! bytes (+ chunk 8) data 0 size)
    data))

; Every 16 bit value, on both channels.
(define all-values (iota 65536 -32768))
(write-wav "all.wav" all-values (reverse all-values))
(save-eff "all.wav" "all-out.wav" '("null"))
(swtest "Same samples from WAV to WAV"
	(lambda () (equal? (wav-data "all.wav") (wav-data "all-out.wav"))) #t)

(define (last-match text pattern)
  (let loop ((pos (string-contains text pattern)))
    (let ((next (string-contains text pattern (+ pos 1))))
      (if next (loop next) pos))))

; The last page of an Ogg stream: at byte 5 the flags, where 4 marks the end of
; the stream, and at byte 6 the number of frames so far.
(define (last-ogg-page fname)
  (let* ((bytes (read-bytes fname))
	 (text (bytevector->string bytes "ISO-8859-1"))
	 (page (last-match text "OggS")))
    (list (string-prefix? "OggS" text)
	  (logand 4 (bytevector-u8-ref bytes (+ page 5)))
	  (bytevector-u64-ref bytes (+ page 6) (endianness little)))))

; meson.build expects this test only if the plugin was built.
(if (plugin-get "write_oggvorbis_file")
    (begin
      (set! write-file "write_oggvorbis_file")
      (save-eff "in.wav" "out.ogg" '("null"))
      (swtest "Export to Ogg Vorbis"
	      (lambda () (last-ogg-page "out.ogg")) (list #t 4 frames))
      (set! write-file "write-file")
      (save-eff "in.wav" "auto.OGG" '("null"))
      (swtest "Ogg Vorbis chosen by write-file"
	      (lambda () (last-ogg-page "auto.OGG")) (list #t 4 frames))))
(if (false-if-exception (plugin-get "write_mp3_file"))
    (begin
      (save-eff "in.wav" "auto.mp3" '("null"))
      (swtest "MP3 chosen by write-file"
	      (lambda () (bytevector-u8-ref (read-bytes "auto.mp3") 0)) 255)
      ; The top bits of byte 3 are 01 for joint stereo.
      (swtest "Default MP3 mode"
	      (lambda ()
		(list (filter-map
		       (lambda (param)
			 (and (string=? (param-label param) "lame mode")
			      (param->string param)))
		       (filter-params (filter-new
				       (plugin-get "write_mp3_file"))))
		      (ash (bytevector-u8-ref (read-bytes "auto.mp3") 3) -6)))
	      '(("1") 1))))

;
; The import functions.
;

; Rate and length of each track, or the error message.
(define (import-lengths . args)
  (catch 'glame-error
    (lambda ()
      (map (lambda (item)
	     (list (gpsm-swfile-samplerate item) (gpsm-item-hsize item)))
	   (gpsm-grp-items (apply gpsm-import args))))
    (lambda (key . args) (car args))))

(define (swapfile-files)
  (let* ((dir (sw-opendir))
	 (names (let loop ((name (sw-readdir dir)))
		  (if (= name -1) '() (cons name (loop (sw-readdir dir)))))))
    (sw-closedir dir)
    (sort names <)))

; Evaluates to the result of an import that must leave nothing in the swapfile.
(define (clean-import import)
  (let* ((before (swapfile-files))
	 (result (catch 'glame-error import (lambda (key . args) (car args)))))
    (if (equal? before (swapfile-files)) result 'files-left)))

; The warning that an import shows.
(define (import-warning fname)
  (call-with-output-string
    (lambda (port)
      (with-error-to-port port (lambda () (gpsm-import fname))))))
(define damage-warning
  "Warning: The file is damaged or incomplete, some audio is missing\n")

(define (close-to? expected tolerance)
  (lambda (value) (<= (abs (- value expected)) tolerance)))

(define both-tracks (list (list rate frames) (list rate frames)))

; The content decides, not the name.
(copy-file "in.wav" "wav-inside.mp3")
(swtest "WAV information"
	(lambda () (import-get-info "wav-inside.mp3"))
	(list "wave" rate 2 frames))
(swtest "WAV import with a wrong name"
	(lambda () (import-lengths "wav-inside.mp3")) both-tracks)
(swtest "Label of an import"
	(lambda () (gpsm-item-label
		    (gpsm-import (string-append (getcwd) "/in.wav"))))
	"in.wav")

; Constant channels: 0.5 and -0.25. The larger value is both RMS and offset.
(write-wav "constant.wav" (make-list 100 16384) (make-list 100 -8192))
(swtest "RMS and DC offset"
	(lambda () (map (close-to? 0.5 0.001) (import-get-stats "constant.wav")))
	'(#t #t))
; Both halves cancel out, except in the RMS.
(define square (append (make-list 50 16384) (make-list 50 -16384)))
(write-wav "square.wav" square square)
(swtest "RMS without DC offset"
	(lambda () (map (lambda (test value) (test value))
			(list (close-to? 0.5 0.001) (close-to? 0 0.0001))
			(import-get-stats "square.wav")))
	'(#t #t))

(swtest "Missing file"
	(lambda () (clean-import (lambda () (gpsm-import "missing.wav"))))
	(strerror ENOENT))
(write-bytes "empty.wav" (make-bytevector 0))
(swtest "Empty file"
	(lambda () (clean-import (lambda () (gpsm-import "empty.wav"))))
	"The file is empty")
(write-bytes "noise.wav" (string->utf8 "This is not audio."))
(swtest "Unknown format"
	(lambda () (clean-import (lambda () (gpsm-import "noise.wav"))))
	"Unknown or unsupported file format")
(truncate-file "in.wav" "header.wav" 30)
(swtest "WAV truncated in the header"
	(lambda () (clean-import (lambda () (gpsm-import "header.wav"))))
	"Unknown or unsupported file format")
(truncate-file "in.wav" "no-data.wav" 44)
(swtest "WAV truncated before the samples"
	(lambda () (clean-import (lambda () (gpsm-import "no-data.wav"))))
	"The file has no audio data")
; Keep what is there. libaudiofile drops an incomplete block at the end.
(truncate-file "in.wav" "half.wav" (+ 44 (* 4 3000)))
(swtest "WAV truncated in the samples"
	(lambda ()
	  (let ((lengths (map cadr (import-lengths "half.wav"))))
	    (list (import-warning "in.wav") (import-warning "half.wav")
		  (length lengths) (apply = lengths)
		  (<= 2000 (car lengths) 3000))))
	(list "" damage-warning 2 #t #t))

(define (repeat-list n lst)
  (apply append (make-list n lst)))
(write-wav "long.wav" (repeat-list 20 left) (repeat-list 20 right))
(write-wav "left.wav" (repeat-list 20 square) (make-list 2000 0))

; Whether an import of left.wav has sound in the left track only. The encoders
; may leave a little noise in the other one.
(define (left-only? fname)
  (map (lambda (item)
	 (> (apply max (map abs (imported-samples item))) 5000))
       (sorted-import fname)))

; The first buffer is dropped only in part, the rest must still arrive.
(swtest "Drop the start of a stream"
	(lambda ()
	  (let* ((item (car (gpsm-grp-items (gpsm-import "in.wav"))))
		 (net (net-new))
		 (in (net-add-node net "swapfile_in"
				   (list "filename" (gpsm-swfile-filename item))))
		 (out (net-add-node net "swapfile_out"
				    '("filename" 777) '("drop" 10)
				    '("flags" 3))))
	    (filter-connect in "out" out "in")
	    (catch 'glame-error (lambda () (net-run net)) (lambda args #f))
	    (let* ((fd (sw-open 777 O_RDONLY))
		   (size (sw-lseek fd 0 SEEK_END)))
	      (sw-close fd)
	      (sw-unlink 777)
	      size)))
	(* 4 (- frames 10)))

(define fractions '())
(define (record-until limit)
  (set! fractions '())
  (lambda (fraction)
    (set! fractions (cons fraction fractions))
    (< fraction limit)))

(swtest "Progress"
	(lambda ()
	  (let ((tracks (import-lengths "long.wav" #f (record-until 2))))
	    (list tracks (length fractions) (apply >= fractions)
		  (<= 0.5 (car fractions) 1))))
	(list (make-list 2 (list rate (* 20 frames))) 4 #t #t))
(swtest "Cancel"
	(lambda ()
	  (let ((result (clean-import
			 (lambda ()
			   (gpsm-import "long.wav" #f (record-until 0.3))))))
	    (list result (length fractions))))
	'(#f 2))
(swtest "Cancel by an error in the progress procedure"
	(lambda ()
	  (clean-import (lambda ()
			  (gpsm-import "long.wav" #f (lambda (x) (car x))))))
	#f)
(swtest "Cancel the statistics"
	(lambda () (import-get-stats "long.wav" (lambda (x) #f))) #f)

(swtest "Import at the same rate"
	(lambda () (import-lengths "in.wav" rate)) both-tracks)
(swtest "Resample to an impossible rate"
	(lambda ()
	  (clean-import (lambda () (gpsm-import "in.wav" 2000000000))))
	"The sample rate must be between 1 and 1000000 Hz")
(if (catch #t (lambda () (plugin-get "Resample")) (lambda args #f))
    (let ((new-rate 11000))
      (swtest "Resample"
	      (lambda () (import-lengths "long.wav" new-rate))
	      (make-list 2 (list new-rate (/ (* 20 frames new-rate) rate))))
      (swtest "Resample to twice the rate"
	      (lambda ()
		(let* ((grp (gpsm-import "long.wav" (* 2 rate)))
		       (samples (append-map imported-samples
					    (gpsm-grp-items grp))))
		  (list (length samples)
			(< (apply max (map abs samples)) 40000))))
	      (list (* 80 frames) #t))
      (swtest "Cancel while resampling"
	      (lambda ()
		(clean-import (lambda ()
				(gpsm-import "long.wav" new-rate
					     (lambda (x) (< x 0.5))))))
	      #f))
    (swtest "Resample without the plugin"
	    (lambda ()
	      (clean-import (lambda () (gpsm-import "in.wav" 11025))))
	    "Cannot resample: the plugin Resample is missing, it needs FFTW 2"))

(if (file-exists? "out.ogg")
    (let ((size (stat:size (stat "out.ogg"))))
      (copy-file "out.ogg" "ogg-inside.wav")
      (swtest "Ogg information"
	      (lambda () (import-get-info "ogg-inside.wav"))
	      (list "ogg" rate 2 frames))
      (swtest "Ogg import"
	      (lambda () (import-lengths "ogg-inside.wav")) both-tracks)
      (save-eff "left.wav" "left.ogg" '("null"))
      (swtest "Channels of an Ogg import"
	      (lambda () (left-only? "left.ogg")) '(#t #f))
      (truncate-file "out.ogg" "header.ogg" 100)
      (swtest "Ogg truncated in the header"
	      (lambda ()
		(clean-import (lambda () (gpsm-import "header.ogg"))))
	      "The Ogg file is damaged or is not Vorbis")
      (save-eff "long.wav" "long.ogg" '("null"))
      (truncate-file "long.ogg" "half.ogg"
		     (quotient (stat:size (stat "long.ogg")) 2))
      (swtest "Ogg truncated in the samples"
	      (lambda ()
		(let ((lengths (map cadr (import-lengths "half.ogg"))))
		  (list (length lengths) (apply = lengths)
			(< 0 (car lengths) (* 20 frames)))))
	      '(2 #t #t))
      (swtest "Cancel an Ogg import"
	      (lambda ()
		(clean-import
		 (lambda ()
		   (gpsm-import "long.ogg" #f (lambda (x) (< x 0.3))))))
	      #f)))

; Needs the encoder and the decoder, which are separate options.
(define (mp3-support?)
  (and (catch #t (lambda () (plugin-get "write_mp3_file")) (lambda args #f))
       (begin
	 (set! write-file "write_mp3_file")
	 (save-eff "in.wav" "out.mp3" '("null"))
	 (not (equal? (import-lengths "out.mp3")
		      "No MP3 support: install libmad and rebuild GLAME")))))

(if (mp3-support?)
    (let ((mp3-tracks? (lambda (tracks)
			 ; LAME adds a delay, and fills up the last frame.
			 (list (map car tracks)
			       (map (lambda (track)
				      (<= frames (cadr track) (+ frames 2304)))
				    tracks))))
	  (good (list (list rate rate) '(#t #t))))
      (save-eff "long.wav" "long.mp3" '("null"))
      (copy-file "out.mp3" "mp3-inside.wav")
      (swtest "MP3 information"
	      (lambda ()
		(let ((info (import-get-info "mp3-inside.wav")))
		  (list (list-head info 3)
			(= (list-ref info 3)
			   (cadar (import-lengths "mp3-inside.wav"))))))
	      (list (list "mp3" rate 2) #t))
      (swtest "MP3 import"
	      (lambda () (mp3-tracks? (import-lengths "mp3-inside.wav"))) good)
      (save-eff "left.wav" "left.mp3" '("null"))
      (swtest "Channels of an MP3 import"
	      (lambda () (left-only? "left.mp3")) '(#t #f))

      ; Zeros, or the rest of a frame, before the first whole frame.
      (let* ((bytes (read-bytes "out.mp3"))
	     (size (bytevector-length bytes))
	     (padded (make-bytevector (+ size 100) 0))
	     (cut (make-bytevector (- size 50)))
	     (full (cadar (import-lengths "out.mp3"))))
	(bytevector-copy! bytes 0 padded 100 size)
	(bytevector-copy! bytes 50 cut 0 (- size 50))
	(write-bytes "padded.mp3" padded)
	(write-bytes "cut.mp3" cut)
	(swtest "MP3 after other data"
		(lambda ()
		  (list (import-warning "padded.mp3")
			(cadar (import-lengths "padded.mp3"))))
		(list "" full))
	; The next frames may need data from the one that is cut.
	(swtest "MP3 cut in a frame"
		(lambda ()
		  (list (import-warning "cut.mp3")
			(< 0 (- full (cadar (import-lengths "cut.mp3")))
			   (* 4 1152))))
		'("" #t))
	; Replace the first bytes after the cut by header, and add it at the
	; end. Only what is cut may be missing, and up to three frames after it.
	(define (import-cut offset header)
	  (let ((rest (make-bytevector (+ (- size offset) 4) 0))
		(header (u8-list->bytevector header)))
	    (bytevector-copy! bytes offset rest 0 (- size offset))
	    (for-each (lambda (pos)
			(bytevector-copy! header 0 rest pos
					  (bytevector-length header)))
		      (list 0 (- size offset)))
	    (write-bytes "rest.mp3" rest)
	    (let ((tracks (import-lengths "rest.mp3")))
	      (list (import-warning "rest.mp3") (map car tracks)
		    (<= 0 (- full (cadar tracks)) (* 4 576))))))
	(define good-cut (list "" (list rate rate) #t))
	(swtest "MP3 cut at each byte of a frame"
		(lambda ()
		  (delete good-cut (map (lambda (offset) (import-cut offset '()))
					(iota 300 1))))
		'())
	; Audio data can look like a header: 44100 Hz mono and 8000 Hz mono.
	(swtest "MP3 cut at data that looks like a header"
		(lambda ()
		  (list (import-cut 50 '(#xff #xfb #x90 #xc4))
			(import-cut 50 '(#xff #xe3 #x88 #xc4))))
		(list good-cut good-cut))
	; The layers 1 and 2 with a free bitrate, at each rate. Such a header
	; hides all frames up to the next one like it.
	(swtest "MP3 cut at data that looks like a free bitrate"
		(lambda ()
		  (delete good-cut
			  (append-map
			   (lambda (layer)
			     (map (lambda (rate)
				    (import-cut 50 (list #xff layer rate 0)))
				  '(0 4 8)))
			   '(#xfc #xfe #xf4 #xf6 #xe4 #xe6))))
		'())
	; One frame can be there by chance, so five in a row are needed. All of
	; them have the same size.
	(let ((import-start
	       (lambda (count)
		 (let ((start (make-bytevector 10000 0)))
		   (bytevector-copy! bytes 0 start 100
				     (quotient (* count 576 size) full))
		   (write-bytes "start.mp3" start)
		   (clean-import (lambda () (gpsm-import "start.mp3")))))))
	  (swtest "Data that looks like a few MP3 frames"
		  (lambda ()
		    (list (import-start 4) (string? (import-start 5))))
		  (list "Unknown or unsupported file format" #f))))

      ; Frames at the end that are skipped, and a tag.
      (let ((append-file
	     (lambda (to from tail)
	       (let* ((bytes (read-bytes from))
		      (size (bytevector-length bytes))
		      (joined (make-bytevector
			       (+ size (bytevector-length tail)))))
		 (bytevector-copy! bytes 0 joined 0 size)
		 (bytevector-copy! tail 0 joined size (bytevector-length tail))
		 (write-bytes to joined)
		 (list (import-warning to)
		       (equal? (import-lengths to) (import-lengths from))
		       (equal? (import-get-info to) (import-get-info from)))))))
	(set! rate 16000)
	(write-wav "fast.wav" left right)
	(set! rate 8000)
	(save-eff "fast.wav" "fast.mp3" '("null"))
	(swtest "MP3 with two sample rates"
		(lambda ()
		  (append-file "two-rates.mp3" "long.mp3"
			       (read-bytes "fast.mp3")))
		(list damage-warning #t #t))
	(swtest "MP3 with a tag at the end"
		(lambda ()
		  (append-file "tag-end.mp3" "out.mp3"
			       (string->utf8 (string-append
					      "TAG" (make-string 125 #\x)))))
		'("" #t #t)))

      ; An ID3 tag of 1000 bytes that contains the start of an MP3 file.
      (let* ((bytes (read-bytes "out.mp3"))
	     (tagged (make-bytevector (+ 1010 (bytevector-length bytes)) 0)))
	(bytevector-copy! (string->utf8 "ID3") 0 tagged 0 3)
	(bytevector-u8-set! tagged 8 7)
	(bytevector-u8-set! tagged 9 104)
	(bytevector-copy! bytes 0 tagged 10 1000)
	(bytevector-copy! bytes 0 tagged 1010 (bytevector-length bytes))
	(write-bytes "tagged.mp3" tagged)
	(swtest "MP3 import with an ID3 tag"
		(lambda ()
		  (list (import-warning "tagged.mp3")
			(equal? (import-lengths "tagged.mp3")
				(import-lengths "out.mp3"))))
		'("" #t))
	(swtest "MP3 with nothing but a tag"
		(lambda ()
		  (truncate-file "tagged.mp3" "tag.mp3" 1010)
		  (clean-import (lambda () (gpsm-import "tag.mp3"))))
		"The file has no MP3 audio"))

      (let* ((bytes (read-bytes "long.mp3"))
	     (size (bytevector-length bytes)))
	(truncate-file "long.mp3" "half.mp3" (quotient size 2))
	(swtest "MP3 truncated in the samples"
		(lambda ()
		  (let ((lengths (map cadr (import-lengths "half.mp3"))))
		    (list (length lengths) (apply = lengths)
			  (< 0 (car lengths) (* 20 frames)))))
		'(2 #t #t))
	; Overwrite a part in the middle.
	(do ((i 0 (+ i 1))) ((= i 3000))
	  (bytevector-u8-set! bytes (+ i (quotient size 2)) 0))
	(write-bytes "damaged.mp3" bytes)
	(swtest "Damaged MP3"
		(lambda () (import-warning "damaged.mp3")) damage-warning))
      (swtest "Cancel an MP3 import"
	      (lambda ()
		(clean-import
		 (lambda ()
		   (gpsm-import "long.mp3" #f (lambda (x) (< x 0.3))))))
	      #f)))
