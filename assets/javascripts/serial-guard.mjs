import { serialAccess } from "./serial-access.mjs?v=serial-navigation-3";

// A running log or flash ends with its document. Links between the docs pages
// keep it (Material swaps the page in); the start page with the live demo loads
// as a whole, to it and from it, and so does every other site. While USB is in
// use such a link opens beside this page instead, and a reload or a closed tab
// asks first (user 2026-12-26: a click in the head bar ended the live log).
export function guardSerialSession(browser = window, access = serialAccess) {
  const { location } = browser;
  const inUse = () => access.owner !== null || access.installerPending;
  // Last in line: whoever keeps the page (Material, the picture viewer) has
  // taken the click by now.
  browser.addEventListener("click", (event) => {
    if (!inUse() || event.defaultPrevented || event.button || event.altKey || event.ctrlKey || event.metaKey || event.shiftKey) return;
    const link = event.target?.closest?.("a[href]");
    if (!link || link.hasAttribute("download") || (link.target && link.target !== "_self")) return;
    const to = new URL(link.href, location.href);
    if (to.protocol !== "http:" && to.protocol !== "https:") return;
    if (to.origin === location.origin && to.pathname === location.pathname && to.search === location.search) {
      // A place on this page; without one the browser would load it again.
      if (to.hash) return;
      event.preventDefault();
      browser.scrollTo({ top: 0 });
      return;
    }
    event.preventDefault();
    const tab = browser.open(to.href, "_blank");
    if (tab) tab.opener = null;
  });
  browser.addEventListener("beforeunload", (event) => {
    if (!inUse()) return;
    event.preventDefault();
    event.returnValue = "";
  });
}
