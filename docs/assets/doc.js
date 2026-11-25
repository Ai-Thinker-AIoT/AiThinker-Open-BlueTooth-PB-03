/* ==========================================================================
   PHY62XX SDK Docs — shared behaviour
   Language switch, theme switch, copy buttons, TOC highlighting, lightbox.
   ========================================================================== */
(function () {
  'use strict';

  function setLang(lang) {
    document.body.classList.toggle('lang-en', lang === 'en');
    document.documentElement.lang = lang === 'en' ? 'en' : 'zh-CN';
    document.querySelectorAll('.pill-btn').forEach(function (b, i) {
      b.classList.toggle('active', (i === 0 && lang === 'zh') || (i === 1 && lang === 'en'));
    });
    try { localStorage.setItem('pb03_doc_lang', lang); } catch (e) { /* private mode */ }
    buildToc();
  }

  function toggleTheme() {
    var isDark = document.documentElement.classList.toggle('dark');
    try { localStorage.setItem('pb03_doc_theme', isDark ? 'dark' : 'light'); } catch (e) { /* private mode */ }
  }

  function toggleSidebar() {
    var sidebar = document.getElementById('sidebar');
    if (sidebar) sidebar.classList.toggle('open');
  }

  function copyText(text) {
    if (navigator.clipboard && window.isSecureContext) {
      return navigator.clipboard.writeText(text);
    }
    return new Promise(function (resolve, reject) {
      var ta = document.createElement('textarea');
      ta.value = text;
      ta.setAttribute('readonly', '');
      ta.style.position = 'fixed';
      ta.style.top = '-1000px';
      ta.style.opacity = '0';
      document.body.appendChild(ta);
      ta.select();
      try {
        document.execCommand('copy') ? resolve() : reject(new Error('copy failed'));
      } catch (err) {
        reject(err);
      } finally {
        ta.remove();
      }
    });
  }

  function copyCode(btn) {
    var block = btn.closest('.code-block');
    if (!block) return;
    var codeEl = block.querySelector('pre code');
    if (!codeEl) return;
    var prev = btn.textContent;
    copyText(codeEl.innerText).then(function () {
      btn.textContent = document.body.classList.contains('lang-en') ? 'Copied!' : '已复制';
      setTimeout(function () { btn.textContent = prev; }, 1500);
    }).catch(function () {
      btn.textContent = document.body.classList.contains('lang-en') ? 'Failed' : '复制失败';
      setTimeout(function () { btn.textContent = prev; }, 1500);
    });
  }

  function openLightbox(src) {
    var img = document.getElementById('lightbox-img');
    var box = document.getElementById('lightbox');
    if (!img || !box) return;
    img.src = src;
    box.classList.add('open');
  }
  function closeLightbox() {
    var box = document.getElementById('lightbox');
    if (box) box.classList.remove('open');
  }

  function buildToc() {
    var isEn = document.body.classList.contains('lang-en');
    var container = document.getElementById(isEn ? 'doc-en' : 'doc-zh');
    var toc = document.getElementById('toc-links');
    if (!container || !toc) return;
    var headings = container.querySelectorAll('h2, h3');
    toc.innerHTML = '';
    headings.forEach(function (h) {
      var a = document.createElement('a');
      a.href = '#' + h.id;
      a.textContent = h.textContent;
      a.className = h.tagName === 'H3' ? 'toc-h3' : 'toc-h2';
      toc.appendChild(a);
    });
    updateTocActive();
  }

  function updateTocActive() {
    var isEn = document.body.classList.contains('lang-en');
    var container = document.getElementById(isEn ? 'doc-en' : 'doc-zh');
    var toc = document.getElementById('toc-links');
    if (!container || !toc) return;
    var headings = Array.prototype.slice.call(container.querySelectorAll('h2, h3'));
    if (!headings.length) return;
    var currentId = headings[0].id;
    for (var i = 0; i < headings.length; i++) {
      if (headings[i].getBoundingClientRect().top <= 110) currentId = headings[i].id;
    }
    toc.querySelectorAll('a').forEach(function (a) {
      a.classList.toggle('active', a.getAttribute('href') === '#' + currentId);
    });
  }

  function init() {
    try {
      if (localStorage.getItem('pb03_doc_theme') === 'dark') {
        document.documentElement.classList.add('dark');
      }
    } catch (e) { /* private mode */ }

    var savedLang = 'zh';
    try { savedLang = localStorage.getItem('pb03_doc_lang') || 'zh'; } catch (e) { /* private mode */ }
    setLang(savedLang === 'en' ? 'en' : 'zh');

    // Close the mobile sidebar when a navigation link is used.
    document.querySelectorAll('.sidebar .nav-item').forEach(function (a) {
      a.addEventListener('click', function () {
        var sidebar = document.getElementById('sidebar');
        if (sidebar && window.matchMedia('(max-width: 820px)').matches) {
          sidebar.classList.remove('open');
        }
      });
    });
  }

  // Expose handlers used by inline onclick attributes.
  window.setLang = setLang;
  window.toggleTheme = toggleTheme;
  window.toggleSidebar = toggleSidebar;
  window.copyCode = copyCode;
  window.openLightbox = openLightbox;
  window.closeLightbox = closeLightbox;

  window.addEventListener('scroll', updateTocActive, { passive: true });
  window.addEventListener('resize', updateTocActive);
  window.addEventListener('load', updateTocActive);
  document.addEventListener('keydown', function (e) {
    if (e.key === 'Escape') closeLightbox();
  });

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
