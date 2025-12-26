#!/bin/bash

# Display menu to the user
echo "Please choose the project:"
echo "1. TrapSnap"
echo "2. WeatherX"

# Prompt the user for their choice
read -p "Enter 1 for TrapSnap or 2 for WeatherX: " choice

# Validate the user input
if [[ "$choice" -eq 1 ]]; then
    project="TrapSnap"
elif [[ "$choice" -eq 2 ]]; then
    project="WeatherX"
else
    echo "Error: Invalid choice."
    exit 1
fi

# Prompt the user for the version
read -p "Enter version (e.g., 1.1.0): " version

# Validate that the version is not empty
if [[ -z "$version" ]]; then
    echo "Error: Version cannot be empty."
    exit 1
fi

# Define the file path and base filename
binfile_path="build/esp32.esp32.esp32s3"
base_filename="WeatherStationMini"

# Construct the new filename with the project and version
renamed_bin_file="${base_filename}_${project}_${version}.ino.bin"
output_archive="${base_filename}_${project}_${version}.ino.bin.tar.bz2"

# Check if the original .bin file exists
input_file="${binfile_path}/WeatherStationMini.ino.bin"
if [[ ! -f "$input_file" ]]; then
    echo "Error: File $input_file does not exist."
    exit 1
fi

# Rename the .bin file
cp "$input_file" "$binfile_path/$renamed_bin_file"
if [[ $? -eq 0 ]]; then
    echo "File renamed to $renamed_bin_file."
else
    echo "Error renaming the file."
    exit 1
fi

# Change the working directory to where the .bin file is located
cd "$binfile_path" || { echo "Error: Unable to change directory to $binfile_path."; exit 1; }

# Create the tar.bz2 archive with the renamed .bin file
tar -cjf "$output_archive" "$renamed_bin_file"

# Check if the archive was created successfully
if [[ $? -eq 0 ]]; then
    echo "Archive $output_archive created successfully."
else
    echo "Error creating the archive."
    exit 1
fi


# Delete the renamed .bin file after creating the archive
rm "$renamed_bin_file"

# Check if the file was deleted successfully
if [[ $? -eq 0 ]]; then
    echo "Renamed .bin file $renamed_bin_file deleted successfully."
else
    echo "Error deleting the renamed .bin file."
    exit 1
fi
