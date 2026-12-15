"use strict";
/**
 * ODRYSS error page: shows failure details from the query string.
 */
var ErrorPage;
(function (ErrorPage) {
    const odr = () => window.odryss;
    function param(name) {
        const m = new URLSearchParams(window.location.search);
        return m.get(name) || "";
    }
    const ERRORS = {
        [-2]: "The server connection failed.",
        [-6]: "The file was not found.",
        [-7]: "The connection timed out.",
        [-21]: "The network connection was refused.",
        [-105]: "The site's server address (DNS) could not be found.",
        [-106]: "There is no internet connection.",
        [-109]: "The server address could not be resolved.",
        [-118]: "The connection timed out.",
        [-200]: "The site's security certificate is not trusted.",
        [-201]: "The site's security certificate has expired.",
        [-202]: "The site's security certificate is not valid.",
        [-501]: "Access was blocked by the privacy engine or the site policy.",
    };
    document.addEventListener("DOMContentLoaded", () => {
        const failedUrl = decodeURIComponent(param("url") || "");
        const desc = decodeURIComponent(param("desc") || "");
        const code = param("code") || "0";
        const n = parseInt(code, 10);
        document.getElementById("headline").textContent = failedUrl
            ? "This page can't be reached" : "Navigation failed";
        document.getElementById("detail").textContent =
            ERRORS[n] || desc || "An unknown error occurred.";
        document.getElementById("code").textContent =
            (failedUrl ? failedUrl + " \u2014 " : "") + "ERR " + code;
        document.getElementById("b-retry").addEventListener("click", () => {
            if (failedUrl) {
                void odr().request("tabs.create", { url: failedUrl });
            }
        });
    });
})(ErrorPage || (ErrorPage = {}));
