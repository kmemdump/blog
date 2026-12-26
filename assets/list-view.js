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
