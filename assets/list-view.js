(function () {
    document.addEventListener("click", function (event) {
        var button = event.target.closest(".view-toggle");
        if (!button) return;

        var section = button.closest("section");
        var list = section ? section.querySelector(".entry-list") : null;
        if (!list) return;

        var compact = list.classList.toggle("flex-view");
        button.setAttribute("aria-pressed", compact ? "true" : "false");
        button.textContent = compact ? "Detailed" : "Compact";
    });

    function fuzzyMatch(title, query) {
        var ti = 0;
        var qi = 0;
        while (ti < title.length && qi < query.length) {
            if (title[ti] === query[qi]) qi++;
            ti++;
        }
        return qi === query.length;
    }

    function filterLists(query) {
        var normalized = query.trim().toLowerCase();
        var sections = document.querySelectorAll(".child-node-pages, .frontmatter-field");
        sections.forEach(function (section) {
            var items = section.querySelectorAll(".entry-list > li");
            var visible = 0;
            items.forEach(function (item) {
                var link = item.querySelector("a");
                var title = (link ? link.textContent : item.textContent).toLowerCase();
                var matches = !normalized || fuzzyMatch(title, normalized);
                item.hidden = !matches;
                if (matches) visible++;
            });
            section.hidden = !!normalized && visible === 0;
        });
    }

    document.addEventListener("input", function (event) {
        if (event.target && event.target.id === "list-search") filterLists(event.target.value);
    });
})();
