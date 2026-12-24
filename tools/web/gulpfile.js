var gulp = require("gulp");
var concat = require("gulp-concat");
var gzip = require("gulp-gzip");
var htmlmin = require("gulp-htmlmin");
var uglify = require("gulp-uglify");
var cssnano = require("gulp-cssnano");
const jsonminify = require("gulp-jsonminify");

const browsersync = require("browser-sync").create();
const compression = require("compression");
const express = require("express");
const path = require("path");
const fs = require("fs");

function stylesConcat() {
  return gulp
    .src(["../../websrc/css/custom.css", "../../websrc/css/bootstrap.min.css"])
    .pipe(
      concat({
        path: "style.css",
        stat: {
          mode: 0666,
        },
      })
    )
    .pipe(cssnano({ preset: "advanced" }))
    .pipe(gulp.dest("../../websrc/min/css/"))
    .pipe(
      gzip({
        append: true,
      })
    )
    .pipe(gulp.dest("../../fs_data/css/"));
}

// Vendor branding css (loaded on demand via hwState.css), kept out of the main bundle
function vendorCss() {
  return gulp
    .src("../../websrc/css/vendors/*.css")
    .pipe(cssnano({ preset: "advanced" }))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/css/vendors/"));
}

function scriptsgz() {
  return gulp
    .src("../../websrc/js/*.js")
    .pipe(uglify({ output: { comments: /@license/ } })) // keep vendor license headers marked @license
    .pipe(gulp.dest("../../websrc/min/js/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/js/"));
}

function imggz() {
  return gulp
    .src("../../websrc/img/**/*.*")
    .pipe(
      gzip({
        append: true,
      })
    )
    .pipe(gulp.dest("../../fs_data/img/"));
}

function htmlgz() {
  return gulp
    .src("../../websrc/html/*.html")
    .pipe(htmlmin({ collapseWhitespace: true, removeComments: true, removeRedundantAttributes: true }))
    .pipe(gulp.dest("../../websrc/min/html/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/html/"));
}

function jsongz() {
  return gulp
    .src("../../websrc/json/*.json")
    .pipe(jsonminify())
    .pipe(gulp.dest("../../websrc/min/json/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/json/"));
}

// Board table is read by the firmware, so it is minified but not gzipped
function boards() {
  return gulp.src("../../websrc/boards/boards.json").pipe(jsonminify()).pipe(gulp.dest("../../fs_data/"));
}

// Задача для запуска веб-сервера
function serve(done) {
  const app = express();

  // Middleware для Gzip сжатия
  app.use(compression());

  // Middleware для обработки запросов к сжатым файлам
  app.use((req, res, next) => {
    let gzippedFilePath;

    if (req.url.endsWith(".gz")) {
      gzippedFilePath = path.join(__dirname, "../../fs_data", req.url);
    } else {
      gzippedFilePath = path.join(__dirname, "../../fs_data", req.url + ".gz");
    }

    if (fs.existsSync(gzippedFilePath)) {
      if (!req.url.endsWith(".gz")) {
        req.url = req.url + ".gz";
      }
      res.set("Content-Encoding", "gzip");
      if (req.url.endsWith(".js.gz")) {
        res.set("Content-Type", "application/javascript");
      } else if (req.url.endsWith(".html.gz")) {
        res.set("Content-Type", "text/html");
      } else if (req.url.endsWith(".css.gz")) {
        res.set("Content-Type", "text/css");
      } else if (req.url.endsWith(".svg.gz")) {
        res.set("Content-Type", "image/svg+xml");
      }
    }
    next();
  });

  // Middleware для обработки запросов к статическим файлам
  app.use(express.static(path.join(__dirname, "../../fs_data")));

  // Middleware для обработки всех остальных запросов
  app.get("*", (req, res) => {
    res.set("Content-Encoding", "gzip");
    res.set("Content-Type", "text/html");
    res.sendFile(path.resolve(__dirname, "../../fs_data/html/loader.html.gz"));
  });

  browsersync.init({
    server: {
      baseDir: "../../fs_data",
      middleware: [app],
    },
    port: 3000,
  });
  done();
}

// Задача для отслеживания изменений в файлах
function watch() {
  gulp.watch(["../../websrc/css/*.css"], stylesConcat);
  gulp.watch(["../../websrc/css/vendors/*.css"], vendorCss);
  gulp.watch(["../../websrc/js/*.js"], scriptsgz);
  gulp.watch(["../../websrc/img/**/*.*"], imggz);
  gulp.watch(["../../websrc/html/*.html"], htmlgz);
  gulp.watch(["../../websrc/json/*.json"], jsongz);
  gulp.watch(["../../websrc/boards/*.json"], boards);
}

const styleTasks = gulp.series(stylesConcat, vendorCss);
const scriptTasks = gulp.series(scriptsgz);
const imgTasks = gulp.series(imggz);
const htmlTasks = gulp.series(htmlgz);
const jsonTasks = gulp.series(jsongz);

exports.xzg = gulp.parallel(styleTasks, scriptTasks, imgTasks, htmlTasks, jsonTasks, boards);
exports.serve = gulp.series(gulp.parallel(styleTasks, scriptTasks, imgTasks, htmlTasks, jsonTasks, boards), serve, watch);
