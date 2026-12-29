; Operations with a disk that fails, see io_errors.c.

(define frames 400000)
; A size in bytes in the middle of a track.
(define middle "500000")
(define start "10000")

(define track (gpsm-newswfile "track"))
(define (read-samples)
  (let* ((fd (sw-open (gpsm-swfile-filename track) O_RDONLY))
	 (vec (sw-read-floatvec fd frames)))
    (sw-close fd)
    vec))
(let ((fd (sw-open (gpsm-swfile-filename track) O_RDWR)))
  (sw-write fd (make-f32vector frames 0.25))
  (sw-close fd)
  (gpsm-invalidate-swapfile (gpsm-swfile-filename track)))
(define original (read-samples))

; Whether the operation throws and leaves everything as it was.
(define (fails? op limit size)
  (let ((items (length (gpsm-grp-items (gpsm-root)))))
    (setenv limit size)
    (let ((result (catch 'glame-error op (lambda args 'error))))
      (unsetenv limit)
      (and (eq? result 'error)
	   (equal? (read-samples) original)
	   (not (gpsm-op-can-undo? track))
	   (= (length (gpsm-grp-items (gpsm-root))) items)))))
(define (normalize)
  (gpsm-normalize track 0 frames 1.0))
(define (mix)
  (gpsm-mix track 0 frames 'stereo))
; Without FFTW, this always fails.
(define (resample)
  (gpsm-resample track 22050))

(swtest "Normalize with a full disk"
	(lambda ()
	  (map (lambda (size) (fails? normalize "WRITE_LIMIT" size))
	       (list start middle)))
	'(#t #t))
(swtest "Normalize with a read error"
	(lambda ()
	  (map (lambda (size) (fails? normalize "READ_LIMIT" size))
	       (list start middle)))
	'(#t #t))
(swtest "Mix with a full disk"
	(lambda ()
	  (map (lambda (size) (fails? mix "WRITE_LIMIT" size))
	       (list start middle)))
	'(#t #t))
(swtest "Mix with a read error"
	(lambda ()
	  (map (lambda (size) (fails? mix "READ_LIMIT" size))
	       (list start middle)))
	'(#t #t))
(swtest "Resample with a full disk and a read error"
	(lambda ()
	  (list (fails? resample "WRITE_LIMIT" middle)
		(fails? resample "READ_LIMIT" middle)))
	'(#t #t))
; The filter fails while the network runs.
(define (copy-track)
  (let ((net (net-new)))
    (nodes-connect
     (list (net-add-node net "swapfile-in"
			 (list "filename" (gpsm-swfile-filename track)))
	   (net-add-node net "swapfile-out"
			 '("filename" 999) '("flags" 3))))
    (net-run net)))
(swtest "Run a network with a full disk"
	(lambda () (fails? copy-track "WRITE_LIMIT" middle))
	#t)
(swtest "Normalize after the errors"
	(lambda ()
	  (list (normalize) (f32vector-ref (read-samples) (- frames 1))))
	'(#t 1.0))
