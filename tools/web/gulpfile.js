var gulp = require("gulp");
var concat = require("gulp-concat");
var gzip = require("gulp-gzip");
var htmlmin = require("gulp-htmlmin");
var uglify = require("gulp-uglify");
var cssnano = require("gulp-cssnano");
const jsonminify = require("gulp-jsonminify");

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

function scriptsgz() {
  return gulp
    .src("../../websrc/js/*.js")
    .pipe(uglify())
    .pipe(gulp.dest("../../websrc/min/js/"))
    .pipe(gzip({ append: true }))
    .pipe(gulp.dest("../../fs_data/js/"));
}

function imggz() {
  return gulp
    .src("../../websrc/img/*.*")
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

const styleTasks = gulp.series(stylesConcat);
const scriptTasks = gulp.series(scriptsgz);
const imgTasks = gulp.series(imggz);
const htmlTasks = gulp.series(htmlgz);
const jsonTasks = gulp.series(jsongz);

exports.xzg = gulp.parallel(styleTasks, scriptTasks, imgTasks, htmlTasks, jsonTasks);
