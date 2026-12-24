const film = document.getElementById("film");
const label = document.getElementById("state");
const button = document.querySelector("#toggle");
const position = document.querySelector("#position");

document.addEventListener("DOMContentLoaded", () => { label.textContent = "Ready"; });
button.onclick = () => { if (film.paused) film.play(); else film.pause(); };
document.getElementById("middle").addEventListener("click", () => {
    film.currentTime = 3;
    if (film.paused) film.play();
});
film.onplay = () => {
    button.textContent = "Pause";
    label.textContent = "Playing";
    label.classList.add("live");
};
film.addEventListener("pause", () => {
    button.textContent = "Resume";
    label.textContent = "Paused";
    label.classList.remove("live");
});
film.ontimeupdate = () => {
    position.textContent = film.currentTime.toFixed(1) + " / " + film.duration.toFixed(1) + " s";
};
film.onended = () => {
    button.textContent = "Replay";
    label.textContent = "Finished";
    label.classList.remove("live");
};
