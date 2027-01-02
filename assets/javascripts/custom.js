document.addEventListener("DOMContentLoaded", function () {
    var titleElement = document.querySelector('.md-header__title');
    if (titleElement) {
        var customBlock = document.createElement('div');
        customBlock.innerHTML = `
            <div class="language-selector">
                <div class="flag-icon">🌍</div>
                <div class="language-list" style="display: none;">
                    <a href="#" title="EN" data-google-lang="en" class="language__img"><img src="/assets/images/flags/gb.svg" alt="EN" width="20" height="15"></a>
                    <a href="#" title="UA" data-google-lang="uk" class="language__img"><img src="/assets/images/flags/ua.svg" alt="UA" width="20" height="15"></a>
                    <a href="#" title="PL" data-google-lang="pl" class="language__img"><img src="/assets/images/flags/pl.svg" alt="PL" width="20" height="15"></a>
                    <a href="#" title="IL" data-google-lang="iw" class="language__img"><img src="/assets/images/flags/il.svg" alt="IL" width="20" height="15"></a>
                    <a href="#" title="DE" data-google-lang="de" class="language__img"><img src="/assets/images/flags/de.svg" alt="DE" width="20" height="15"></a>
                    <a href="#" title="FR" data-google-lang="fr" class="language__img"><img src="/assets/images/flags/fr.svg" alt="FR" width="20" height="15"></a>
                    <a href="#" title="ES" data-google-lang="es" class="language__img"><img src="/assets/images/flags/es.svg" alt="ES" width="20" height="15"></a>
                    <a href="#" title="IT" data-google-lang="it" class="language__img"><img src="/assets/images/flags/it.svg" alt="IT" width="20" height="15"></a>
                    <a href="#" title="NL" data-google-lang="nl" class="language__img"><img src="/assets/images/flags/nl.svg" alt="NL" width="20" height="15"></a>
                    <a href="#" title="RU" data-google-lang="ru" class="language__img"><img src="/assets/images/flags/ru.svg" alt="RU" width="20" height="15"></a>
                    <a href="#" title="ZH" data-google-lang="zh-CN" class="language__img"><img src="/assets/images/flags/cn.svg" alt="ZH" width="20" height="15"></a>
                </div>
            </div>`;
        customBlock.className = 'language';
        titleElement.parentNode.insertBefore(customBlock, titleElement.nextSibling);
    }
});


document.addEventListener('DOMContentLoaded', function () {
    var flagIcon = document.querySelector('.flag-icon');
    var languageList = document.querySelector('.language-list');

    flagIcon.addEventListener('click', function () {
        languageList.style.display = languageList.style.display === 'none' ? 'flex' : 'none';
    });

    document.addEventListener('click', function (event) {
        if (!flagIcon.contains(event.target) && !languageList.contains(event.target)) {
            languageList.style.display = 'none';
        }
    });
});


