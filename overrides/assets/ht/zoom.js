// A click on a picture shows it large, over the page. The picture is a plain
// link to its file, so it also opens without this script. Left and right go
// through the pictures of the page, a click or Esc closes.
(function () {
  let box, image, text, list = [], at = 0;

  function build() {
    box = document.createElement('dialog');
    box.className = 'ht-large';
    box.setAttribute('aria-label', 'Picture');
    box.tabIndex = -1;
    box.innerHTML = '<figure><img alt=""><figcaption></figcaption></figure>' +
      '<button type="button" class="ht-large__step" data-step="-1" aria-label="Previous picture"><svg viewBox="0 0 24 24"><path d="M15.4 7.4 14 6l-6 6 6 6 1.4-1.4L10.8 12z"/></svg></button>' +
      '<button type="button" class="ht-large__step" data-step="1" aria-label="Next picture"><svg viewBox="0 0 24 24"><path d="M8.6 16.6 10 18l6-6-6-6-1.4 1.4 4.6 4.6z"/></svg></button>';
    image = box.querySelector('img');
    text = box.querySelector('figcaption');
    box.addEventListener('click', (event) => {
      const step = event.target.closest('[data-step]');
      if (step) show(at + Number(step.dataset.step));
      else box.close();
    });
    box.addEventListener('keydown', (event) => {
      if (event.key === 'ArrowRight') show(at + 1);
      else if (event.key === 'ArrowLeft') show(at - 1);
      else return;
      event.preventDefault();
    });
    box.addEventListener('close', () => { list[at]?.focus({ preventScroll: true }); });
  }

  function show(index) {
    if (index < 0 || index >= list.length) return;
    at = index;
    const small = list[at].querySelector('img');
    const round = getComputedStyle(small);
    image.src = list[at].href;
    image.alt = small.alt;
    image.width = small.getAttribute('width');
    image.height = small.getAttribute('height');
    // The corners of the small picture, in its own proportion.
    image.style.borderRadius = round.borderRadius.includes('%') ? round.borderRadius
      : (parseFloat(round.borderRadius) / small.offsetWidth * 100) + '% / ' + (parseFloat(round.borderRadius) / small.offsetHeight * 100) + '%';
    // A whole screen keeps its black glass and thin frame.
    // Its corner is worked out for this size (pages.css).
    const frame = small.closest('.ht-pic--screen,.ht-pics--screens');
    image.className = frame ? 'ht-large__screen' : '';
    if (frame) {
      image.style.borderRadius = '';
      if (image.width === image.height) image.classList.add('ht-large__screen--square');
      else if (image.width < image.height) image.classList.add('ht-large__screen--upright');
    }
    text.textContent = list[at].closest('figure').querySelector('figcaption')?.textContent || '';
    box.querySelector('[data-step="-1"]').hidden = at === 0;
    box.querySelector('[data-step="1"]').hidden = at === list.length - 1;
  }

  document.addEventListener('click', (event) => {
    const link = event.target.closest?.('a.ht-zoom');
    if (!link || event.button || event.ctrlKey || event.metaKey || event.shiftKey) return;
    event.preventDefault();
    event.stopPropagation();
    if (!box) build();
    document.body.append(box);
    list = [...document.querySelectorAll('a.ht-zoom')];
    show(list.indexOf(link));
    box.showModal();
    box.focus();
  }, true);
})();
