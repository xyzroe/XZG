""" Create version header and tracker file if missing """

import datetime
import os
import sys

VERSION_HEADER = "version.h"

sys.path.append("./tools")
from func import print_logo, print_colored

print_logo()


def get_formatted_date(dateTimeBuild):
    return dateTimeBuild.strftime("%Y%m%d")


def read_version_from_file(file_path):
    if os.path.exists(file_path):
        with open(file_path, "r") as file:
            for line in file:
                if "#define VERSION" in line:
                    version = line.split('"')[1]
                    return version
    return None


def write_version_to_file(file_path, version):
    print_colored(f"file_path: {file_path}", "magenta")
    header_content = f"""// AUTO GENERATED FILE
#ifndef VERSION
    #define VERSION "{version}"
#endif
"""
    with open(file_path, "w") as file:
        file.write(header_content)


dateTimeBuild = datetime.datetime.now()
current_date = get_formatted_date(dateTimeBuild)

# Determine the project directory
PROJECT_DIR = os.getcwd()  # Use the current working directory
VERSION_HEADER_DIR = os.path.join(PROJECT_DIR, "main", "const")

# Ensure the directory exists
if not os.path.exists(VERSION_HEADER_DIR):
    os.makedirs(VERSION_HEADER_DIR)

VERSION_HEADER = os.path.join(VERSION_HEADER_DIR, VERSION_HEADER)

current_version = read_version_from_file(VERSION_HEADER)

if current_version is None:
    new_version = current_date
elif current_version.startswith(current_date) or current_version > current_date:
    new_version = current_version
else:
    new_version = current_date

write_version_to_file(VERSION_HEADER, new_version)

print_colored(f"Build: {new_version}", "magenta")
