(function () {
    var STORAGE_KEY = "theme";
    var root = document.documentElement;
    var media = window.matchMedia ? window.matchMedia("(prefers-color-scheme: dark)") : null;

    function readStoredTheme() {
        try {
            var value = localStorage.getItem(STORAGE_KEY);
            return value === "dark" || value === "light" ? value : null;
        } catch (error) {
            return null;
        }
    }

    function systemTheme() {
        return media && media.matches ? "dark" : "light";
    }

    function currentTheme() {
        return readStoredTheme() || root.getAttribute("data-theme") || systemTheme();
    }

    function applyStoredTheme() {
        var stored = readStoredTheme();
        if (stored) root.setAttribute("data-theme", stored);
        else root.removeAttribute("data-theme");
    }

    function updateButton() {
        var button = document.getElementById("theme-toggle");
        if (!button) return;
        var next = currentTheme() === "dark" ? "light" : "dark";
        button.textContent = next === "dark" ? "Dark" : "Light";
        button.setAttribute("aria-label", "Switch to " + next + " mode");
    }

    applyStoredTheme();

    document.addEventListener("DOMContentLoaded", function () {
        updateButton();

        var button = document.getElementById("theme-toggle");
        if (button) {
            button.addEventListener("click", function () {
                var next = currentTheme() === "dark" ? "light" : "dark";
                try {
                    localStorage.setItem(STORAGE_KEY, next);
                } catch (error) {
                    // Ignore storage failures; the theme still applies for this page.
                }
                root.setAttribute("data-theme", next);
                updateButton();
            });
        }

        if (media) {
            var onSystemChange = function () {
                if (!readStoredTheme()) {
                    root.removeAttribute("data-theme");
                    updateButton();
                }
            };
            if (media.addEventListener) media.addEventListener("change", onSystemChange);
            else if (media.addListener) media.addListener(onSystemChange);
        }
    });
})();
