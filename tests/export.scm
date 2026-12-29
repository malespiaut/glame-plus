; Exporting gpsm items to files with gpsm-export.

(use-modules (ice-9 binary-ports) (ice-9 ftw) (rnrs bytevectors) (srfi srfi-1))

(define rate 8000)
(define frames 5000)
(define left (map (lambda (i) (- (/ i 6000.0) 0.5)) (iota frames)))
(define right (map (lambda (i) (/ (modulo i 300) 400.0)) (iota frames)))
(define mixed (map (lambda (l r) (/ (+ l r) 2)) left right))

(define (make-track samples position)
  (let* ((item (gpsm-newswfile "track"))
	 (fd (sw-open (gpsm-swfile-filename item) O_RDWR)))
    (sw-write fd (list->f32vector samples))
    (sw-close fd)
    (gpsm-invalidate-swapfile (gpsm-swfile-filename item))
    (gpsm-swfile-set-samplerate! item rate)
    (gpsm-swfile-set-position! item position)
    item))

(define (make-group . tracks)
  (let ((grp (gpsm-newgrp "group")))
    (for-each (lambda (track vpos) (gpsm-item-place grp track 0 vpos))
	      tracks (iota (length tracks)))
    grp))

(define mono (make-track left 0.0))
(define stereo (make-group (make-track left -1.57) (make-track right 1.57)))

(define (import-samples item)
  (let* ((fd (sw-open (gpsm-swfile-filename item) O_RDONLY))
	 (vec (sw-read-floatvec fd (gpsm-item-hsize item))))
    (sw-close fd)
    (f32vector->list vec)))

(define (import-tracks fname)
  (sort (gpsm-grp-items (gpsm-import fname))
	(lambda (a b) (< (gpsm-item-vposition a) (gpsm-item-vposition b)))))

; Allow for 16 bit samples, and for the angle that is not exactly pi/2.
(define (close? a b)
  (and (= (length a) (length b))
       (every (lambda (x y) (< (abs (- x y)) 0.001)) a b)))

; Whether the file has the right rate and these channels, and nothing else.
(define (holds? fname . channels)
  (let ((tracks (import-tracks fname)))
    (and (= (length tracks) (length channels))
	 (every (lambda (track samples)
		  (and (= (gpsm-swfile-samplerate track) rate)
		       (close? (import-samples track) samples)))
		tracks channels))))

(define (file-bytes fname)
  (call-with-input-file fname get-bytevector-all #:binary #t))

(define (write-text fname text)
  (call-with-output-file fname (lambda (port) (display text port))))

(define old-text "This file must survive.")
(define (old-file-kept? fname)
  (equal? (file-bytes fname) (string->utf8 old-text)))

(define (temporary-files dir)
  (scandir dir (lambda (name) (string-suffix? ".tmp" name))))

(define (error-of thunk)
  (catch 'glame-error
	 (lambda () (thunk) 'no-error)
	 (lambda (key . args) (if (null? args) 'no-message (car args)))))


; Rendering

(swtest "Export one track"
	(lambda ()
	  (gpsm-export mono "mono.wav")
	  (holds? "mono.wav" left))
	#t)
(swtest "Export two tracks"
	(lambda ()
	  (gpsm-export stereo "stereo.wav")
	  (holds? "stereo.wav" left right))
	#t)
(swtest "Render to mono"
	(lambda ()
	  (gpsm-export stereo "to-mono.wav" '((render . mono)))
	  (holds? "to-mono.wav" mixed))
	#t)
(swtest "Render to stereo"
	(lambda ()
	  (let ((half (map (lambda (l) (/ l 2)) left)))
	    (gpsm-export mono "to-stereo.wav" '((render . stereo)))
	    (holds? "to-stereo.wav" half half)))
	#t)


; File types

; Whether the file sounds like these channels. Some compressions change the
; samples a little, and add up to one block at the end. libaudiofile leaves out
; an incomplete block of 64 frames when it reads "ima4" from "aifc".
(define (sounds-like? fname . channels)
  (let ((tracks (map import-samples (import-tracks fname))))
    (and (= (length tracks) (length channels))
	 (every (lambda (track samples)
		  (and (< (- frames 64) (length track) (+ frames 4096))
		       ; srfi-1 maps up to the end of the shorter list.
		       (< (/ (apply + (map (lambda (x y) (abs (- x y)))
					   track samples))
			     frames)
			  0.03)))
		tracks channels))))

; Files of the type "raw" have no header, so nothing can read them back. They
; have at least one byte for each sample.
(swtest "Every type, compression and format on offer"
	(lambda ()
	  (append-map
	   (lambda (type)
	     (append-map
	      (lambda (compression)
		(filter-map
		 (lambda (format)
		   (let ((settings `((type . ,(car type))
				     (compression . ,(car compression))
				     (format . ,format))))
		     (gpsm-export stereo "any" settings)
		     (and (not (cond
				((string=? (car type) "raw")
				 (>= (stat:size (stat "any")) (* 2 frames)))
				((string=? (car type) "smp")
				 (sounds-like? "any" mixed))
				(else (sounds-like? "any" left right))))
			  settings)))
		 (cdr compression)))
	      (cddr type)))
	   (export-types)))
	'())
(swtest "Uppercase extension"
	(lambda ()
	  (gpsm-export mono "UPPER.WAV")
	  (holds? "UPPER.WAV" left))
	#t)
(swtest "Unknown type"
	(lambda () (error-of (lambda () (gpsm-export mono "file.xyz"))))
	"Unknown file type")
(swtest "Unknown format"
	(lambda ()
	  (string? (error-of (lambda ()
			       (gpsm-export mono "f.wav"
					    '((format . "3 bit")))))))
	#t)

; meson.build expects these only with libaudiofile. It takes any number of
; channels for these types, but stores at most one and two.
(if (assoc "aiff" (export-types))
    (begin
      (swtest "More tracks than the type can hold"
	      (lambda ()
		(gpsm-export stereo "two.smp")
		(gpsm-export (make-group (make-track left -1.57)
					 (make-track right 1.57)
					 (make-track '(0.0) 0.0))
			     "three.avr")
		(list (holds? "two.smp" mixed)
		      (holds? "three.avr" left right)))
	      '(#t #t))
      (swtest "Stereo in a type for one channel"
	      (lambda ()
		(write-text "old.smp" old-text)
		(list (error-of (lambda ()
				  (gpsm-export stereo "old.smp"
					       '((render . stereo)))))
		      (old-file-kept? "old.smp")
		      (temporary-files ".")))
	      '("The file type does not support this number of channels"
		#t ()))))

; Whether the first bytes, or any bytes, are this text.
(define (has-text? fname text)
  (string-contains
   (list->string (map integer->char (bytevector->u8-list (file-bytes fname))))
   text))

; meson.build expects these only if the plugins were built.
(if (assoc "ogg vorbis" (export-types))
    (begin
      (swtest "Ogg Vorbis by extension"
	      (lambda ()
		(gpsm-export stereo "file.ogg"
			     '((title . "A \"title\"") (ogg-quality . 1)))
		(list (has-text? "file.ogg" "OggS")
		      (integer? (has-text? "file.ogg" "TITLE=A \"title\""))))
	      '(0 #t))
      ; The channel count is at byte 39: a page header of 28 bytes, then
      ; "\x01vorbis" and the version.
      (swtest "Ogg Vorbis channels"
	      (lambda ()
		(map (lambda (item render)
		       (gpsm-export item "file.ogg" `((render . ,render)))
		       (bytevector-u8-ref (file-bytes "file.ogg") 39))
		     (list mono stereo mono stereo
			   (make-group (make-track left 0.0)
				       (make-track left 0.0)
				       (make-track left 0.0)))
		     '(original original stereo mono original)))
	      '(1 2 2 1 2))))
(if (assoc "mp3" (export-types))
    (swtest "MP3 by extension"
	    (lambda ()
	      (map (lambda (render)
		     (gpsm-export stereo "file.mp3"
				  `((render . ,render) (title . "A title")))
		     (let ((bytes (file-bytes "file.mp3")))
		       ; The top bits of byte 3 are 11 for mono.
		       (list (bytevector-u8-ref bytes 0)
			     (= 3 (ash (bytevector-u8-ref bytes 3) -6))
			     (integer? (has-text? "file.mp3" "TAGA title")))))
		   '(original mono)))
	    '((255 #f #t) (255 #t #t))))


; Progress, and what happens to files

(define (cancel fraction) #f)

(swtest "Progress"
	(lambda ()
	  (let ((fractions '()))
	    (list (gpsm-export mono "progress.wav" '()
			       (lambda (fraction)
				 (set! fractions (cons fraction fractions))))
		  (pair? fractions)
		  (every (lambda (f) (<= 0.0 f 1.0)) fractions)
		  (apply >= fractions))))
	'(#t #t #t #t))
(swtest "Cancel over an existing file"
	(lambda ()
	  (write-text "old.wav" old-text)
	  (list (gpsm-export stereo "old.wav" '() cancel)
		(old-file-kept? "old.wav")
		(temporary-files ".")))
	'(#f #t ()))
(swtest "Error in the progress procedure"
	(lambda ()
	  (list (error-of (lambda ()
			    (gpsm-export stereo "old.wav" '()
					 (lambda (fraction)
					   (throw 'glame-error "stop")))))
		(old-file-kept? "old.wav")
		(temporary-files ".")))
	'("stop" #t ()))
; Ctrl-C does the same in the console. Use the alarm signal, because the
; handler of SIGINT belongs to the console.
(define long-track (make-track '() 0.0))
(let ((fd (sw-open (gpsm-swfile-filename long-track) O_RDWR)))
  (sw-write fd (make-f32vector 8000000 0.1))
  (sw-close fd)
  (gpsm-invalidate-swapfile (gpsm-swfile-filename long-track)))
(swtest "Signal without a progress procedure"
	(lambda ()
	  (sigaction SIGALRM (lambda (sig) (throw 'glame-error "signal")))
	  (list (error-of (lambda ()
			    (setitimer ITIMER_REAL 0 0 0 5000)
			    (gpsm-export long-track "old.wav"
					 '((render . stereo)))))
		(old-file-kept? "old.wav")
		(temporary-files ".")))
	'("signal" #t ()))
(swtest "Different sample rates over an existing file"
	(lambda ()
	  (let ((slow (make-track right 0.0)))
	    (gpsm-swfile-set-samplerate! slow 4000)
	    (list (error-of (lambda ()
			      (gpsm-export (make-group (make-track left 0.0)
						       slow)
					   "old.wav")))
		  (old-file-kept? "old.wav")
		  (temporary-files "."))))
	'("The tracks have different sample rates" #t ()))

; A file size limit stands in for a full disk.
(sigaction SIGXFSZ SIG_IGN)
(define (export-with-limit type bytes)
  (setrlimit 'fsize bytes #f)
  (let ((error (error-of (lambda ()
			   (gpsm-export stereo "old.wav" `((type . ,type)))))))
    (setrlimit 'fsize #f #f)
    error))

; With room for all but the last byte, only the end of the file is missing.
(swtest "Full disk over an existing file"
	(lambda ()
	  (write-text "old.wav" old-text)
	  (filter-map
	   (lambda (type)
	     (gpsm-export stereo "size" `((type . ,(car type))))
	     (let ((errors (map (lambda (bytes)
				  (export-with-limit (car type) bytes))
				(list 1000 (- (stat:size (stat "size")) 1)))))
	       (and (not (and (every string? errors)
			      (old-file-kept? "old.wav")
			      (null? (temporary-files "."))))
		    (cons (car type) errors))))
	   (export-types)))
	'())
; The FLAC encoder does not start if it cannot write its header, or with such a
; sample rate. libaudiofile then returned a file that crashed GLAME. Run the
; filter itself on a full disk, because gpsm-export does not write to devices.
(define (write-flac fname)
  (let ((net (net-new)))
    (nodes-connect
     (list (net-add-node net "swapfile-in"
			 (list "filename" (gpsm-swfile-filename mono)))
	   (net-add-node net "write-file" (list "filename" fname)
			 '("compression" 530)))) ; AF_COMPRESSION_FLAC
    (error-of (lambda () (net-run net)))))
(if (assoc "aiff" (export-types))
    (swtest "FLAC encoder that does not start"
	    (lambda ()
	      (symlink "/dev/full" "full.flac")
	      (write-flac "full.flac")
	      (setrlimit 'fsize 10 #f)
	      (write-flac "short.flac")
	      (setrlimit 'fsize #f #f)
	      (write-text "old.flac" old-text)
	      (let ((track (make-track left 0.0)))
		(gpsm-swfile-set-samplerate! track 88211)
		(list (string? (error-of (lambda ()
					   (gpsm-export track "old.flac"))))
		      (old-file-kept? "old.flac")
		      (temporary-files "."))))
	    '(#t #t ())))
; A network, because gpsm-export does not show the problem if only one track is
; empty. The encoder got too few channels, and the filter crashed.
(define (ogg-channels . tracks)
  (let* ((net (net-new))
	 (writer (net-add-node net "write_oggvorbis_file"
			       '("filename" "net.ogg"))))
    (for-each (lambda (track)
		(nodes-connect
		 (list (net-add-node net "swapfile-in"
				     (list "filename"
					   (gpsm-swfile-filename track)))
		       writer)))
	      tracks)
    (net-run net)
    (bytevector-u8-ref (file-bytes "net.ogg") 39)))
(if (assoc "ogg vorbis" (export-types))
    (swtest "Ogg Vorbis with empty tracks"
	    (lambda ()
	      (let ((full (make-track (make-list 30000 0.25) 0.0))
		    (empty (make-track '() 0.0)))
		(list (ogg-channels full empty)
		      (ogg-channels empty full)
		      (ogg-channels empty empty))))
	    '(2 2 2)))
; Vorbis has no mode for such a rate.
(swtest "Ogg Vorbis with a bad sample rate"
	(lambda ()
	  (let ((track (make-track left 0.0)))
	    (gpsm-swfile-set-samplerate! track 1000000)
	    (string? (error-of (lambda () (gpsm-export track "f.ogg"))))))
	#t)

; Root may write anywhere but in /proc.
(define locked-dir (if (zero? (getuid)) "/proc" "locked"))
(mkdir "locked")
(chmod "locked" #o500)
(swtest "Unwritable directory"
	(lambda ()
	  (string? (error-of (lambda ()
			       (gpsm-export mono
					    (string-append locked-dir
							   "/f.wav"))))))
	#t)
(swtest "Not a regular file"
	(lambda ()
	  (error-of (lambda ()
		      (gpsm-export mono "locked" '((type . "wave"))))))
	"This is not a regular file")

(swtest "Replace the target of a symbolic link"
	(lambda ()
	  (write-text "target.wav" old-text)
	  (chmod "target.wav" #o640)
	  (symlink "target.wav" "link.wav")
	  (gpsm-export mono "link.wav")
	  (list (stat:type (lstat "link.wav"))
		(holds? "target.wav" left)
		(stat:perms (stat "target.wav"))))
	`(symlink #t ,#o640))
