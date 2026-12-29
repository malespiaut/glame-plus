; Operations on tracks: normalize.

(define rate 8000)

(define (write-samples item samples)
  (let ((fd (sw-open (gpsm-swfile-filename item) O_RDWR)))
    (sw-write fd (list->f32vector samples))
    (sw-close fd)
    (gpsm-invalidate-swapfile (gpsm-swfile-filename item))))

(define (read-samples item)
  (let* ((fd (sw-open (gpsm-swfile-filename item) O_RDONLY))
	 (vec (sw-read-floatvec fd (gpsm-item-hsize item))))
    (sw-close fd)
    (f32vector->list vec)))

(define (new-track samples)
  (let ((track (gpsm-newswfile "track")))
    (gpsm-swfile-set-samplerate! track rate)
    (write-samples track samples)
    track))

; A group with the tracks below each other, each at its own start.
(define (new-group starts . tracks)
  (let ((grp (gpsm-newgrp "group")))
    (for-each (lambda (track start vpos)
		(gpsm-item-place grp track start vpos))
	      tracks starts (iota (length tracks)))
    grp))

(define (sine amplitude freq len)
  (map (lambda (i) (* amplitude (sin (/ (* 2 3.14159265 freq i) rate))))
       (iota len)))

(define (peak samples)
  (apply max (map abs samples)))

(define (near? a b)
  (< (abs (- a b)) 0.0002))

(define (same? a b)
  (and (= (length a) (length b))
       (not (memq #f (map near? a b)))))

(define (scaled factor samples)
  (map (lambda (sample) (* factor sample)) samples))

; Whether the operation threw an error.
(define (error? op)
  (catch 'glame-error (lambda () (op) #f) (lambda args #t)))

(define frames 20000)
(define quiet (sine 0.1 100 frames))
(define quieter (sine 0.05 250 frames))


; Normalize

(define track (new-track quiet))
(define original (read-samples track))
(swtest "Normalize to a peak"
	(lambda ()
	  (list (gpsm-normalize track 0 frames 0.8)
		(same? (read-samples track) (scaled 8 quiet))))
	'(#t #t))
(swtest "Undo of normalize"
	(lambda ()
	  (gpsm-op-undo track)
	  (list (equal? (read-samples track) original)
		(gpsm-op-can-undo? track)))
	'(#t #f))

; The period of the sine is a whole number of samples.
(swtest "Normalize to an RMS value"
	(lambda ()
	  (gpsm-normalize track 0 frames 0.5 100)
	  (near? (peak (read-samples track)) (* 0.5 (sqrt 2))))
	#t)
(gpsm-op-undo track)

(swtest "Normalize silence"
	(lambda ()
	  (let ((silence (new-track (make-list 100 0.0))))
	    (list (gpsm-normalize silence 0 100 1.0)
		  (peak (read-samples silence)))))
	'(#t 0.0))

(swtest "Normalize to a wrong level"
	(lambda () (error? (lambda () (gpsm-normalize track 0 frames 0.0))))
	#t)

(swtest "Normalize a track that is linked twice"
	(lambda ()
	  (gpsm-normalize (new-group '(0 0) track (gpsm-swfile-link track))
			  0 frames 0.8)
	  (same? (read-samples track) (scaled 8 quiet)))
	#t)
(gpsm-op-undo-and-forget (gpsm-item-parent track))

; The parts of the file that the links have in the range add up to all of it.
(define (normalize-links start1 start2 from)
  (let* ((linked (new-track quiet))
	 (grp (new-group (list start1 start2) linked (gpsm-swfile-link linked))))
    (list (gpsm-normalize grp from frames 0.8)
	  (same? (read-samples linked) (scaled 8 quiet)))))
(swtest "Normalize a track that is linked at two places"
	(lambda ()
	  (list (normalize-links 0 frames 0)
		(normalize-links frames 0 0)
		(normalize-links 0 frames (/ frames 2))))
	'((#t #t) (#t #t) (#t #t)))

; Both tracks get the same factor. The range starts before the second track
; and ends behind the first one.
(define second (new-track quieter))
(define grp (new-group '(0 1000) track second))
(define (splice samples from factor)
  (append (list-head samples from) (scaled factor (list-tail samples from))))
(swtest "Normalize a range of a group"
	(lambda ()
	  (gpsm-normalize grp 500 (* 2 frames) 1.0)
	  (map same? (map read-samples (list track second))
	       (list (splice quiet 500 10) (scaled 10 quieter))))
	'(#t #t))
(swtest "Undo of a group in one step"
	(lambda ()
	  (gpsm-op-undo grp)
	  (list (same? (read-samples track) quiet)
		(same? (read-samples second) quieter)
		(gpsm-op-can-undo? grp)))
	'(#t #t #f))

; Cancel after the first of the two tracks is scaled.
(define (cancel-late part)
  (< part 0.75))
(define (untouched? op)
  (let ((before (map read-samples (list track second))))
    (list (op)
	  (equal? before (map read-samples (list track second)))
	  (gpsm-op-can-undo? grp))))
(swtest "Cancel normalize"
	(lambda ()
	  (untouched?
	   (lambda () (gpsm-normalize grp 0 (* 2 frames) 1.0 0 cancel-late))))
	'(#f #t #f))
(swtest "Error in the progress procedure"
	(lambda ()
	  (untouched?
	   (lambda ()
	     (gpsm-normalize grp 0 (* 2 frames) 1.0 0
			     (lambda (part) (car part))))))
	'(#f #t #f))
