#!/usr/bin/env python3

import time
import os
import sys
import shutil
import subprocess

# Create this file to avoid rebuilding web files
NO_WEB_UPDATE = "tools/web/.no_web_update"

sys.path.append("./tools")
# from func import print_logo, print_colored


# print_logo()


def get_git_commit_sha():
    try:
        result = subprocess.run(
            ["git", "log", "-n", "1", "--pretty=format:%h", "--", "./websrc"],
            capture_output=True,
            text=True,
            check=True,
        )
        return result.stdout.strip()
    except subprocess.CalledProcessError as e:
        print(f"Failed to get Git commit SHA: {e}")
        return None


def npm_install():
    marker_file = ".npm_install_marker"
    if not os.path.exists(marker_file):
        subprocess.run(["npm", "install"], check=True)
        with open(marker_file, "w") as f:
            f.write("npm install executed")
    else:
        print("npm install already executed. Skipping.")


def run_gulp():
    process = subprocess.Popen(
        ["npx", "gulp", "xzg"], stdout=subprocess.PIPE, stderr=subprocess.PIPE
    )
    for line in iter(process.stdout.readline, b""):
        print(line.decode().strip())
    process.stdout.close()
    process.wait()


def get_directory_size(directory, block_size=4096):
    total_size = 0
    for dirpath, dirnames, filenames in os.walk(directory):
        for f in filenames:
            fp = os.path.join(dirpath, f)
            if os.path.exists(fp):
                file_size = os.path.getsize(fp)
                rounded_size = (file_size + block_size - 1) // block_size * block_size
                total_size += rounded_size
    return total_size


def calculate_filesystem_size(directory, metadata_overhead=0.12, block_size=4096):
    size = get_directory_size(directory, block_size)
    size = int(size * (1 + metadata_overhead))
    size = (size + block_size - 1) // block_size * block_size
    return size


def build_filesystem():
    try:
        project_dir = os.getcwd()
        filesystem_dir = os.path.join(project_dir, "data")
        size_file_path = os.path.join(project_dir, "websrc", "size.fs")

        if os.path.exists(size_file_path):
            with open(size_file_path, "r") as size_file:
                filesystem_size = int(size_file.read().strip())
            print(
                f"Using existing filesystem size from {size_file_path}: {filesystem_size} bytes"
            )
        else:
            filesystem_size = calculate_filesystem_size(filesystem_dir)
            with open(size_file_path, "w") as size_file:
                size_file.write(str(filesystem_size))
            print(
                f"Calculated and saved filesystem size to {size_file_path}: {filesystem_size} bytes"
            )

        build_dir = os.path.join(project_dir, "build")
        filesystem_image = os.path.join(build_dir, "littlefs.bin")
        mklittlefs_path = os.path.join(project_dir, "tools", "mklittlefs", "mklittlefs")

        if not os.path.exists(mklittlefs_path):
            print(f"Path to mklittlefs tool is not set or invalid: {mklittlefs_path}")
            return False

        print(f"Building filesystem image at {filesystem_image}")
        print(f"Using mklittlefs tool at {mklittlefs_path}")
        print(f"Filesystem directory: {filesystem_dir}")
        print(f"Filesystem size: {filesystem_size} bytes")

        cmd = [
            mklittlefs_path,
            "-c",
            filesystem_dir,
            "-b",
            "4096",
            "-p",
            "256",
            "-s",
            str(filesystem_size),
            filesystem_image,
        ]

        print(f"Executing: {' '.join(cmd)}")
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode == 0:
            return True
        else:
            print(f"Error: {result.stderr}")
            return False
    except Exception as e:
        print(f"An error occurred: {e}")
        return False


def build_html():
    if (not os.path.exists(NO_WEB_UPDATE)) or any(
        target in sys.argv for target in ["buildfs", "uploadfs"]
    ):

        print("")
        print("Try to build WEB files")
        print("")
        print("Current directory: " + os.getcwd())

        os.makedirs("./fs_data", exist_ok=True)

        git_commit_sha = get_git_commit_sha()
        if git_commit_sha:
            os.makedirs("./fs_data/x", exist_ok=True)
            with open("./fs_data/x/commit", "w") as f:
                f.write(git_commit_sha)
            print(f"Git commit SHA saved to ./fs_data/x/commit: {git_commit_sha}")

        os.chdir("./tools/web/")

        npm_install()
        run_gulp()

        # macOS Finder metadata must not end up in the LittleFS image
        for root, _, files in os.walk("../../fs_data"):
            for f in files:
                if f == ".DS_Store":
                    os.remove(os.path.join(root, f))

        print("")
        print("Finish building WEB files")

        # os.chdir("../../")

        # Create the stamp file to indicate successful completion
        # with open(os.path.join(os.getcwd(), "build_html.stamp"), "w") as f:
        #    f.write("Build HTML completed")

        # if not build_filesystem():
        #    print("Failed to build filesystem. Exiting.")
        #    sys.exit(1)
        # print("File system built successfully")

        # src_fs_path = os.path.join(os.getcwd(), "build", "littlefs.bin")
        # dest_fs_path = os.path.join(os.getcwd(), "bin", "XZG.fs.bin")
        # os.makedirs("./bin", exist_ok=True)

        # shutil.copy(src_fs_path, dest_fs_path)
        # print(f"File system copied to {dest_fs_path}")

        # if any(target in sys.argv for target in ["buildfs"]):
        #    sys.exit(0)

    # if not any(target in sys.argv for target in ["--clean", "erase"]):


build_html()
