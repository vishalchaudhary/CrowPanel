// Cycles the hero screen through the projects' screenshots. Stops for people who
// prefer reduced motion, and pauses while the pointer is on the screen.
(function () {
  var slides = document.querySelectorAll(".screen .slide");
  var caption = document.querySelector(".device-caption");
  if (slides.length < 2) return;
  if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) return;
  var i = 0, paused = false;
  var screen = document.querySelector(".screen");
  screen.addEventListener("mouseenter", function () { paused = true; });
  screen.addEventListener("mouseleave", function () { paused = false; });
  setInterval(function () {
    if (paused || document.hidden) return;
    slides[i].classList.remove("is-on");
    i = (i + 1) % slides.length;
    slides[i].classList.add("is-on");
    if (caption) caption.textContent = slides[i].getAttribute("data-caption");
  }, 3800);
})();
